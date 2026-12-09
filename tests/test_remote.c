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
 * Unit test of the remote files (src/remote.c) against a FAKE ssh, a shell
 * script which the test puts first on the PATH.  The fake ignores the options
 * and the host, writes its arguments to a log and runs the remote command
 * (the sh script which lmsb sends) on this computer, so the scripts which lmsb
 * sends really run: reading, the identity check, the temporary name and the
 * rename, the backup, the mode, links.  Some host names make the fake misbehave
 * (down, short read, wait for a fifo).  Nothing uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "files.h"
#include "remote.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>

#define MAX_MESSAGES 16

static char bin[PATH_MAX * 2];
static char data[PATH_MAX * 2];
static char tmp[PATH_MAX * 2];
static char log_path[PATH_MAX * 2];
static char fifo[PATH_MAX * 2];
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


static const char fake_ssh[] =
    "#!/bin/sh\n"
    "# The fake ssh of the test.\n"
    "echo \"$*\" >> \"${FAKE_LOG}\"\n"
    "while [ ${#} -gt 0 ]; do\n"
    "    case \"${1}\" in\n"
    "        -o) shift 2 ;;\n"
    "        -T) shift ;;\n"
    "        --) shift; break ;;\n"
    "        *) break ;;\n"
    "    esac\n"
    "done\n"
    "host=\"${1}\"\n"
    "shift\n"
    "case \"${host}\" in\n"
    "    down.example)\n"
    "        echo 'ssh: Could not resolve hostname down.example' >&2\n"
    "        exit 255 ;;\n"
    "    short.example)\n"
    "        sh -c \"${*}\" | head -c 30\n"
    "        exit 0 ;;\n"
    "    warn.example)\n"
    "        echo 'Warning: Permanently added warn.example to the list of '"
    "'known hosts.' >&2 ;;\n"
    "    hang.example)\n"
    "        read line < \"${FAKE_FIFO}\" ;;\n"
    "esac\n"
    "exec sh -c \"${*}\"\n";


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
read_file(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *bytes = malloc(1);
    size_t used = 0;
    size_t capacity = 1;

    *length = 0;
    if (stream == NULL) {
        free(bytes);

        return NULL;
    }
    while (1) {
        char chunk[4096];
        size_t n = fread(chunk, 1, sizeof chunk, stream);

        if (n == 0) {
            break;
        }
        if (used + n + 1 > capacity) {
            capacity = (used + n + 1) * 2;
            bytes = realloc(bytes, capacity);
        }
        memcpy(bytes + used, chunk, n);
        used += n;
    }
    fclose(stream);
    bytes[used] = '\0';
    *length = used;

    return bytes;
}


/* Whether the file holds exactly the text. */
static int
file_is(const char *path, const char *text, size_t length)
{
    size_t got = 0;
    char *bytes = read_file(path, &got);
    int same = bytes != NULL && got == length && memcmp(bytes, text, got) == 0;

    free(bytes);

    return same;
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
    file_release(&file);
    file_init(&file, buffer);
    file.backup = 1;
}


static void
setup_net(void)
{
    buffer = buffer_new();
    CHECK(buffer != NULL);
    file_init(&file, buffer);
    net_init(&net, buffer, &file, on_message, on_loaded, &messages);
}


/* The name of a file in the remote directory, on a host. */
static void
remote_name(char *name, size_t size, const char *host, const char *leaf)
{
    snprintf(name, size, "/ssh:%s:%s/%s", host, data, leaf);
}


static void
local_name(char *path, size_t size, const char *leaf)
{
    snprintf(path, size, "%s/%s", data, leaf);
}


/* Open a remote name through the file layer and wait for the end. */
static enum files_status
open_and_wait(const char *name)
{
    char text[NET_MESSAGE];
    enum files_status status = file_open(&file, name, text, sizeof text);

    net_wait(&net);

    return status;
}


static void
test_names(void)
{
    char host[256];
    char path[PATH_MAX * 4];
    char error[300];

    CHECK(remote_is_name("/ssh:host:/a") != 0);
    CHECK(remote_is_name("/ssh:host") == 0);
    CHECK(remote_is_name("ssh:host:/a") == 0);
    CHECK(remote_is_name("/home/x") == 0);
    CHECK(remote_is_name("") == 0);

    CHECK(remote_parse("/ssh:user@host.example:/tmp/a b", host, sizeof host,
                       path, sizeof path, error, sizeof error) == 0);
    CHECK_TEXT(host, "user@host.example");
    CHECK_TEXT(path, "/tmp/a b");
    CHECK(remote_parse("/ssh:h:rel/path", host, sizeof host, path,
                       sizeof path, error, sizeof error) == 0);
    CHECK_TEXT(path, "rel/path");
    CHECK(remote_parse("/ssh:h:/a:b:c", host, sizeof host, path, sizeof path,
                       error, sizeof error) == 0);
    CHECK_TEXT(path, "/a:b:c");
    CHECK(remote_parse("/ssh:h:", host, sizeof host, path, sizeof path, error,
                       sizeof error) != 0);
    CHECK(strstr(error, "no path") != NULL);
    CHECK(remote_parse("/ssh::/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:-oProxyCommand=x:/a", host, sizeof host, path,
                       sizeof path, error, sizeof error) != 0);
    CHECK(strstr(error, "not good") != NULL);
    CHECK(remote_parse("/ssh:-v:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:-:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:a b:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:a;b:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:a'b:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:@h:/a", host, sizeof host, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/home/x", host, sizeof host, path, sizeof path, error,
                       sizeof error) != 0);
    CHECK(remote_parse("/ssh:abcdefghij:/a", host, 5, path, sizeof path,
                       error, sizeof error) != 0);
    CHECK(remote_parse("/ssh:h:/abcdefghij", host, sizeof host, path, 5,
                       error, sizeof error) != 0);
}


static void
test_open(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];
    char *big = malloc(2 * 1024 * 1024 + 3);
    size_t i;

    /* A file with CRLF, NUL and no final line end. */
    local_name(local, sizeof local, "a.txt");
    write_file(local, "one\r\ntwo\0three\nlast", 19);
    remote_name(name, sizeof name, "user@host.example", "a.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1);
    CHECK(strncmp(messages.text[0], "Read 19 bytes from ", 19) == 0);
    CHECK(messages.is_error[0] == 0);
    CHECK(messages.loaded == 1);
    CHECK(buffer_is("one\r\ntwo\0three\nlast", 19));
    CHECK(buffer_modified(buffer) == 0);
    CHECK(file.path != NULL && strcmp(file.path, name) == 0);
    CHECK(file.backend != NULL);
    CHECK(file.identity.exists == 1 && file.identity.size == 19);
    {
        struct stat info;

        CHECK(stat(local, &info) == 0);
        CHECK(file.identity.modified.tv_sec == info.st_mtim.tv_sec);
    }
    CHECK(net_active(&net) == 0);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    /* The ssh program got the options and the host after the dashes. */
    {
        size_t length = 0;
        char *log = read_file(log_path, &length);

        CHECK(log != NULL && strstr(log, "-T -o BatchMode=yes -o "
                                    "ConnectTimeout=20 -- user@host.example "
                                    "sh -c ") != NULL);
        free(log);
    }

    /* A big file, in many pieces. */
    for (i = 0; i < 2 * 1024 * 1024 + 3; i++) {
        big[i] = conv_char(conv_i64('a' + i % 26));
        if (i % 80 == 79) {
            big[i] = '\n';
        }
    }
    local_name(local, sizeof local, "big.txt");
    write_file(local, big, 2 * 1024 * 1024 + 3);
    remote_name(name, sizeof name, "h", "big.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(buffer_is(big, 2 * 1024 * 1024 + 3));
    free(big);

    /* A file which does not exist: an empty buffer, the name is kept. */
    remote_name(name, sizeof name, "h", "nothing.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strstr(messages.text[0], "new file") != NULL);
    CHECK(buffer_is("", 0));
    CHECK(file.path != NULL && strcmp(file.path, name) == 0);
    CHECK(file.identity.exists == 0);

    /* An empty file. */
    local_name(local, sizeof local, "empty.txt");
    write_file(local, "", 0);
    remote_name(name, sizeof name, "h", "empty.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(buffer_is("", 0));
    CHECK(file.identity.exists == 1 && file.identity.size == 0);

    /* Names with blanks and quotes. */
    local_name(local, sizeof local, "it's a $HOME \"file\"");
    write_file(local, "odd name\n", 9);
    remote_name(name, sizeof name, "h", "it's a $HOME \"file\"");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(buffer_is("odd name\n", 9));
}


/* A file of more than 16 MiB (the old limit of the job runner) is read whole:
 * a remote file has no limit but that of a local one. */
static void
test_large(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];
    char *chunk = malloc(1 << 20);
    FILE *stream;
    int i;

    memset(chunk, 'x', 1 << 20);
    local_name(local, sizeof local, "huge.txt");
    stream = fopen(local, "wb");
    CHECK(stream != NULL);
    for (i = 0; stream != NULL && i < 17; i++) {
        CHECK(fwrite(chunk, 1, 1 << 20, stream) == conv_size(1 << 20));
    }
    if (stream != NULL) {
        fclose(stream);
    }
    free(chunk);
    remote_name(name, sizeof name, "h", "huge.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strstr(messages.text[0], "Read 17825792 bytes") != NULL);
    CHECK(buffer_size(buffer) == conv_size(17 << 20));
    CHECK(unlink(local) == 0);
}


static void
test_open_errors(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];
    char text[NET_MESSAGE];
    char hostile[PATH_MAX * 4];
    size_t before;

    local_name(local, sizeof local, "keep.txt");
    write_file(local, "kept\n", 5);
    remote_name(name, sizeof name, "h", "keep.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(buffer_is("kept\n", 5));

    /* A directory. */
    snprintf(name, sizeof name, "/ssh:h:%s", data);
    messages.count = 0;
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "is a directory") != NULL);
    CHECK(buffer_is("kept\n", 5));
    CHECK(strstr(file.path, "keep.txt") != NULL);

    /* The host is down. */
    remote_name(name, sizeof name, "down.example", "keep.txt");
    messages.count = 0;
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "Could not resolve") != NULL);
    CHECK(buffer_is("kept\n", 5));
    CHECK(strstr(file.path, "keep.txt") != NULL);
    CHECK(file.path[5] == 'h');

    /* A short read is noticed. */
    remote_name(name, sizeof name, "short.example", "big.txt");
    messages.count = 0;
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "ended early") != NULL);
    CHECK(buffer_is("kept\n", 5));

    /* A name which is not safe starts no job. */
    before = net_active(&net);
    snprintf(hostile, sizeof hostile, "/ssh:-oProxyCommand=touch x:/a");
    CHECK(file_open(&file, hostile, text, sizeof text) == FILES_ERROR);
    CHECK(strstr(text, "not good") != NULL);
    CHECK(net_active(&net) == before);
    CHECK(file_open(&file, "/ssh:h:", text, sizeof text) == FILES_ERROR);

    /* Without a table of buffers the text goes into the one buffer, also
     * when it was changed while the text was on its way. */
    remote_name(name, sizeof name, "h", "a.txt");
    messages.count = 0;
    CHECK(file_open(&file, name, text, sizeof text) == FILES_PENDING);
    CHECK(buffer_insert(buffer, 0, 0, "mine ", 5) == 0);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strstr(messages.text[0], "Read ") != NULL);
    CHECK(buffer_size(buffer) > 0 && buffer_modified(buffer) == 0);

    /* No ssh program: the message says which. */
    setenv("PATH", bin, 1);
    {
        char dir[PATH_MAX * 4];

        snprintf(dir, sizeof dir, "%s/emptydir", root);
        mkdir(dir, 0700);
        setenv("PATH", dir, 1);
    }
    CHECK(file_open(&file, name, text, sizeof text) == FILES_ERROR);
    CHECK(strstr(text, "ssh is not installed") != NULL);
    CHECK(strstr(text, "prereqs.list") != NULL);
    setenv("PATH", original_path, 1);
}


/* A warning of ssh on its error output is not a part of the file. */
static void
test_warning(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];

    local_name(local, sizeof local, "warn.txt");
    write_file(local, "text\nmore\n", 10);
    remote_name(name, sizeof name, "warn.example", "warn.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strncmp(messages.text[0], "Read 10 bytes from ", 19) == 0);
    CHECK(buffer_is("text\nmore\n", 10));
    CHECK(buffer_modified(buffer) == 0);

    /* A write with the warning goes through too. */
    CHECK(buffer_insert(buffer, 0, 0, "new ", 4) == 0);
    messages.count = 0;
    {
        char text[NET_MESSAGE];

        CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    }
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strncmp(messages.text[0], "Wrote ", 6) == 0);
    CHECK(file_is(local, "new text\nmore\n", 14));
}


static void
test_save(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];
    char backup[PATH_MAX * 5];
    char text[NET_MESSAGE];
    struct stat info;
    char *big;
    size_t length;
    size_t i;

    local_name(local, sizeof local, "s.txt");
    snprintf(backup, sizeof backup, "%s.bak", local);
    write_file(local, "old\n", 4);
    chmod(local, 0640);
    remote_name(name, sizeof name, "h", "s.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(buffer_insert(buffer, 0, 0, "new ", 4) == 0);
    CHECK(buffer_modified(buffer) != 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(strstr(text, "in the background") != NULL);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strncmp(messages.text[0], "Wrote 8 bytes to ", 17) == 0);
    CHECK(file_is(local, "new old\n", 8));
    CHECK(file_is(backup, "old\n", 4));
    CHECK(stat(local, &info) == 0 && (info.st_mode & 0777) == 0640);
    CHECK(buffer_modified(buffer) == 0);
    CHECK(file.saved_once == 1);
    CHECK(file.identity.exists == 1 && file.identity.size == 8);
    CHECK(count_matching(data, ".lmsb-save.") == 0);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    /* The second save makes no new backup and needs no force. */
    CHECK(buffer_insert(buffer, 0, 0, "again ", 6) == 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(file_is(local, "again new old\n", 14));
    CHECK(file_is(backup, "old\n", 4));
    CHECK(file_check_disk(&file, text, sizeof text) == FILES_OK);

    /* Another program changes the file: the save is refused, then forced. */
    write_file(local, "somebody else wrote this\n", 25);
    CHECK(buffer_insert(buffer, 0, 0, "x", 1) == 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "was changed on the other computer") !=
          NULL);
    CHECK(file_is(local, "somebody else wrote this\n", 25));
    CHECK(buffer_modified(buffer) != 0);
    messages.count = 0;
    CHECK(file_save(&file, 1, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(file_is(local, "xagain new old\n", 15));
    CHECK(count_matching(data, ".lmsb-save.") == 0);

    /* The same size and a different time is a change too. */
    {
        struct timespec times[2];

        CHECK(stat(local, &info) == 0);
        times[0] = info.st_atim;
        times[1] = info.st_mtim;
        times[1].tv_sec += 100;
        CHECK(utimensat(AT_FDCWD, local, times, 0) == 0);
    }
    CHECK(buffer_insert(buffer, 0, 0, "y", 1) == 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(file_is(local, "xagain new old\n", 15));

    /* A file which was removed meanwhile is a change as well. */
    CHECK(unlink(local) == 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(access(local, F_OK) != 0);

    /* A new file through file_set_path: made with the mode of the umask. */
    local_name(local, sizeof local, "created.txt");
    remote_name(name, sizeof name, "h", "created.txt");
    unlink(local);
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    CHECK(file.backend != NULL && file.identity.exists == 0);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(file_is(local, "yxagain new old\n", 16));
    {
        mode_t mask = umask(0);

        umask(mask);
        CHECK(stat(local, &info) == 0);
        CHECK((info.st_mode & 0777) == (0666 & ~mask));
    }
    snprintf(backup, sizeof backup, "%s.bak", local);
    CHECK(access(backup, F_OK) != 0);

    /* A file which appeared after "new file" is also a change. */
    remote_name(name, sizeof name, "h", "late.txt");
    local_name(local, sizeof local, "late.txt");
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    write_file(local, "late\n", 5);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(file_is(local, "late\n", 5));

    /* A directory which does not exist. */
    snprintf(name, sizeof name, "/ssh:h:%s/no/such/dir/f.txt", data);
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);

    /* A host which is down. */
    remote_name(name, sizeof name, "down.example", "x.txt");
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    messages.count = 0;
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "Could not resolve") != NULL);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    /* A link is followed and stays. */
    local_name(local, sizeof local, "target.txt");
    write_file(local, "target\n", 7);
    {
        char link_path[PATH_MAX * 4];

        local_name(link_path, sizeof link_path, "link.txt");
        unlink(link_path);
        CHECK(symlink("target.txt", link_path) == 0);
        remote_name(name, sizeof name, "h", "link.txt");
        fresh();
        CHECK(open_and_wait(name) == FILES_PENDING);
        CHECK(buffer_insert(buffer, 0, 0, "L", 1) == 0);
        messages.count = 0;
        CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
        net_wait(&net);
        CHECK(messages.count == 1 && messages.is_error[0] == 0);
        CHECK(lstat(link_path, &info) == 0 && S_ISLNK(info.st_mode) != 0);
        CHECK(file_is(local, "Ltarget\n", 8));
    }

    /* A big save goes through the standard input of ssh. */
    big = malloc(3 * 1024 * 1024);
    for (i = 0; i < 3 * 1024 * 1024; i++) {
        big[i] = conv_char(conv_i64('A' + i % 26));
        if (i % 100 == 99) {
            big[i] = '\n';
        }
    }
    CHECK(buffer_load_bytes(buffer, big, 3 * 1024 * 1024) == 0);
    remote_name(name, sizeof name, "h", "big-out.txt");
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    net_wait(&net);
    local_name(local, sizeof local, "big-out.txt");
    CHECK(file_is(local, big, 3 * 1024 * 1024));
    free(big);
    LMSB_UNUSED(length);
}


/* Run the jobs until the messages are there. */
static void
wait_messages(size_t count)
{
    int turns;

    for (turns = 0; turns < 5000 && messages.count < count; turns++) {
        struct timespec nap = { 0, 2000000 };

        net_poll(&net);
        nanosleep(&nap, NULL);
    }
}


static void
test_save_while_busy(void)
{
    char name[PATH_MAX * 4];
    char local[PATH_MAX * 4];
    char text[NET_MESSAGE];
    int fd;

    remote_name(name, sizeof name, "hang.example", "busy.txt");
    local_name(local, sizeof local, "busy.txt");
    unlink(local);
    CHECK(buffer_load_bytes(buffer, "busy\n", 5) == 0);
    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(net_active(&net) == 1);
    net_poll(&net);
    CHECK(net_wait_ms(&net) > 0);

    /* A second save of the same file waits in the queue: it is not refused,
     * and it runs after the first. */
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(net_active(&net) == 2);
    net_poll(&net);
    CHECK(net_active(&net) == 2);

    /* Let the fake end the first one, then the second. */
    messages.count = 0;
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "go\n", 3) == 3);
    close(fd);
    wait_messages(1);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(net_active(&net) == 1);
    CHECK(file_is(local, "busy\n", 5));
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "go\n", 3) == 3);
    close(fd);
    net_wait(&net);
    CHECK(net_active(&net) == 0);
    CHECK(net_wait_ms(&net) == -1);
    CHECK(messages.count == 2 && messages.is_error[1] == 0);
    CHECK(file_is(local, "busy\n", 5));

    /* Freeing the net with a job which runs kills it. */
    CHECK(buffer_insert(buffer, 0, 0, "q", 1) == 0);
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(net_active(&net) == 1);
}


static void
test_local_unchanged(void)
{
    char local[PATH_MAX * 4];
    char text[NET_MESSAGE];
    char name[PATH_MAX * 4];

    /* A remote file, then local ones: the file is local again. */
    local_name(local, sizeof local, "a.txt");
    remote_name(name, sizeof name, "h", "a.txt");
    fresh();
    CHECK(open_and_wait(name) == FILES_PENDING);
    CHECK(file.backend != NULL);
    CHECK(file_open(&file, local, text, sizeof text) == FILES_OK);
    CHECK(file.backend == NULL);
    CHECK(strcmp(file.path, local) == 0);
    CHECK(buffer_is("one\r\ntwo\0three\nlast", 19));
    CHECK(buffer_insert(buffer, 0, 0, "L", 1) == 0);
    CHECK(file_save(&file, 0, text, sizeof text) == FILES_OK);
    CHECK(file_is(local, "Lone\r\ntwo\0three\nlast", 20));
    CHECK(net_active(&net) == 0);

    CHECK(file_set_path(&file, name, text, sizeof text) == FILES_OK);
    CHECK(file.backend != NULL);
    CHECK(file_set_path(&file, local, text, sizeof text) == FILES_OK);
    CHECK(file.backend == NULL);
    CHECK(file_open(&file, "/nonexistent-dir-x/f", text, sizeof text) ==
          FILES_NEW);
    CHECK(file.backend == NULL);
    CHECK(file_check_disk(&file, text, sizeof text) == FILES_OK);
}


static void
test_remote_open_api(void)
{
    char name[PATH_MAX * 4];
    char text[NET_MESSAGE];

    remote_name(name, sizeof name, "h", "a.txt");
    fresh();
    CHECK(remote_open(&net, name, text, sizeof text) == 0);
    CHECK(net_active(&net) == 1);
    net_wait(&net);
    CHECK(buffer_is("Lone\r\ntwo\0three\nlast", 20));
    CHECK(remote_open(&net, "/home/x", text, sizeof text) != 0);
    CHECK(strstr(text, "not a remote name") != NULL);

    /* Many jobs at once: the ninth and the later ones wait in the queue and
     * are not refused; every one of them reads the file. */
    {
        int i;

        messages.count = 0;
        for (i = 0; i < NET_OPS + 4; i++) {
            CHECK(remote_open(&net, name, text, sizeof text) == 0);
        }
        CHECK(net_active(&net) == NET_OPS + 4);
        net_wait(&net);
        CHECK(net_active(&net) == 0);
        CHECK(messages.count == NET_OPS + 4);
        for (i = 0; i < NET_OPS + 4 && i < MAX_MESSAGES; i++) {
            CHECK(messages.is_error[i] == 0);
        }
    }
}


int
main(void)
{
    char script[PATH_MAX * 4];
    const char *old = getenv("PATH");

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("remote") != 0) {
        return 1;
    }
    snprintf(original_path, sizeof original_path, "%s",
             old != NULL ? old : "/usr/bin:/bin");
    snprintf(bin, sizeof bin, "%s/bin", root);
    snprintf(data, sizeof data, "%s/data", root);
    snprintf(tmp, sizeof tmp, "%s/tmp", root);
    snprintf(log_path, sizeof log_path, "%s/ssh.log", root);
    snprintf(fifo, sizeof fifo, "%s/fifo", root);
    CHECK(mkdir(bin, 0700) == 0);
    CHECK(mkdir(data, 0700) == 0);
    CHECK(mkdir(tmp, 0700) == 0);
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(script, sizeof script, "%s/ssh", bin);
    write_file(script, fake_ssh, sizeof fake_ssh - 1);
    CHECK(chmod(script, 0700) == 0);
    {
        char path[98304];

        snprintf(path, sizeof path, "%s:%s", bin, original_path);
        setenv("PATH", path, 1);
        CHECK(strlen(path) < sizeof original_path);
        memcpy(original_path, path, strlen(path) + 1);
    }
    setenv("FAKE_LOG", log_path, 1);
    setenv("FAKE_FIFO", fifo, 1);
    setenv("TMPDIR", tmp, 1);

    setup_net();
    test_names();
    test_open();
    test_open_errors();
    test_warning();
    test_large();
    test_save();
    test_local_unchanged();
    test_remote_open_api();
    test_save_while_busy();
    net_free(&net);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
    file_release(&file);
    buffer_free(buffer);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_remote: all checks passed\n");

    return 0;
}
