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

/* Remote files and the network jobs.  See remote.h. */

#define _POSIX_C_SOURCE 200809L

#include "remote.h"
#include "conv.h"
#include "unused.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define POLL_MS 20
#define HOST_MAX 256
#define REMOTE_PATH_MAX 1024
#define SCRIPT_MAX 8192
#define SSH_OPTIONS "-T -o BatchMode=yes -o ConnectTimeout=20"

#define META_TAG "B-META "
#define NEW_TAG "B-NEW\n"
#define CHANGED_TAG "B-CHANGED"
#define ERROR_TAG "B-ERR "

/* The script which reads a file: the first line says what there is. */
static const char read_script[] =
    "f=%s\n"
    "if [ -d \"$f\" ]; then echo 'B-ERR is a directory'; exit 9; fi\n"
    "if [ ! -e \"$f\" ]; then echo B-NEW; exit 0; fi\n"
    "if [ ! -f \"$f\" ]; then echo 'B-ERR not a regular file'; exit 9; fi\n"
    "m=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null) || exit 9\n"
    "echo \"B-META $m\"\n"
    "exec cat \"$f\"\n";

/* The script which writes a file from its standard input. */
static const char save_script[] =
    "f=%s\n"
    "check=%d\n"
    "expect='%s'\n"
    "backup=%d\n"
    "f=$(readlink -f \"$f\" 2>/dev/null || printf '%%s' \"$f\")\n"
    "cur=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null || echo none)\n"
    "if [ \"$check\" = 1 ] && [ \"$cur\" != \"$expect\" ]; then\n"
    "    cat >/dev/null; echo B-CHANGED; exit 5\n"
    "fi\n"
    "if [ -d \"$f\" ]; then\n"
    "    cat >/dev/null; echo 'B-ERR is a directory'; exit 9\n"
    "fi\n"
    "t=$(mktemp \"$(dirname \"$f\")/.lmsb-save.XXXXXX\") || {\n"
    "    cat >/dev/null; echo 'B-ERR cannot make a temporary file'; exit 9\n"
    "}\n"
    "if ! cat > \"$t\"; then\n"
    "    rm -f \"$t\"; echo 'B-ERR cannot write the file'; exit 9\n"
    "fi\n"
    "if [ -e \"$f\" ]; then\n"
    "    chmod --reference=\"$f\" \"$t\" 2>/dev/null || true\n"
    "else\n"
    "    chmod \"$(printf '%%o' $((0666 & ~$(umask))))\" \"$t\" || true\n"
    "fi\n"
    "if [ \"$backup\" = 1 ] && [ -e \"$f\" ]; then\n"
    "    cp -p \"$f\" \"$f.bak\" || {\n"
    "        rm -f \"$t\"; echo 'B-ERR cannot make the backup'; exit 9\n"
    "    }\n"
    "fi\n"
    "mv -f \"$t\" \"$f\" || {\n"
    "    rm -f \"$t\"; echo 'B-ERR cannot rename the file'; exit 9\n"
    "}\n"
    "m=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null) || m='0 0'\n"
    "echo \"B-META $m\"\n";


/* ---- Small helpers ---- */

static void
tell(struct net *net, int is_error, const char *text)
{
    if (net->message != NULL) {
        net->message(net->context, is_error, text);
    }
}


int
net_have_program(const char *name)
{
    const char *path = getenv("PATH");
    const char *start;
    char candidate[PATH_MAX];

    if (path == NULL) {
        path = "/usr/bin:/bin";
    }
    start = path;
    while (1) {
        const char *end = strchr(start, ':');
        size_t length = end != NULL ? conv_size(end - start) : strlen(start);

        if (length == 0) {
            snprintf(candidate, sizeof candidate, "./%s", name);
        } else if (length + strlen(name) + 2 <= sizeof candidate) {
            memcpy(candidate, start, length);
            candidate[length] = '/';
            strcpy(candidate + length + 1, name);
        } else {
            candidate[0] = '\0';
        }
        if (candidate[0] != '\0' && access(candidate, X_OK) == 0) {
            struct stat info;

            if (stat(candidate, &info) == 0 && S_ISREG(info.st_mode) != 0) {
                return 1;
            }
        }
        if (end == NULL) {
            break;
        }
        start = end + 1;
    }

    return 0;
}


int
net_quote(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    if (size < 3) {
        return 1;
    }
    out[used] = '\'';
    used++;
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\'') {
            if (used + 5 >= size) {
                return 1;
            }
            memcpy(out + used, "'\\''", 4);
            used += 4;
        } else {
            if (used + 2 >= size) {
                return 1;
            }
            out[used] = text[i];
            used++;
        }
    }
    out[used] = '\'';
    used++;
    out[used] = '\0';

    return 0;
}


/* Make a new file with mode 0600 in the temporary directory. */
static int
make_temp(char *path, size_t size)
{
    const char *base = getenv("TMPDIR");
    int fd;
    int n;

    if (base == NULL || base[0] == '\0') {
        base = "/tmp";
    }
    n = snprintf(path, size, "%s/lmsb-net-XXXXXX", base);
    if (n < 0 || conv_size(n) >= size) {
        path[0] = '\0';

        return -1;
    }
    fd = mkstemp(path);
    if (fd < 0) {
        path[0] = '\0';

        return -1;
    }
    if (fchmod(fd, 0600) != 0) {
        close(fd);
        unlink(path);
        path[0] = '\0';

        return -1;
    }

    return fd;
}


int
net_make_private(const char *bytes, size_t length, char *path, size_t size)
{
    int fd = make_temp(path, size);
    size_t done = 0;

    if (fd < 0) {
        return 1;
    }
    while (done < length) {
        ssize_t n = write(fd, bytes + done, length - done);

        if (n <= 0) {
            close(fd);
            unlink(path);
            path[0] = '\0';

            return 1;
        }
        done += conv_size(n);
    }
    if (close(fd) != 0) {
        unlink(path);

        return 1;
    }

    return 0;
}


static int
op_append(struct net_op *op, const char *bytes, size_t length)
{
    if (op->length + length + 1 > op->capacity) {
        size_t wanted = op->capacity != 0 ? op->capacity : 1024;
        char *grown;

        while (wanted < op->length + length + 1) {
            wanted *= 2;
        }
        grown = realloc(op->data, wanted);
        if (grown == NULL) {
            return 1;
        }
        op->data = grown;
        op->capacity = wanted;
    }
    memcpy(op->data + op->length, bytes, length);
    op->length += length;
    op->data[op->length] = '\0';

    return 0;
}


/* Keep the last bytes of the error output of a job (apart from its text). */
static void
op_error_output(void *context, int id, const char *data, size_t length)
{
    struct net_op *op = context;
    size_t room = sizeof op->error - 1;

    LMSB_UNUSED(id);
    if (length >= room) {
        data += length - room;
        length = room;
        op->error_length = 0;
    } else if (op->error_length + length > room) {
        size_t drop = op->error_length + length - room;

        memmove(op->error, op->error + drop, op->error_length - drop);
        op->error_length -= drop;
    }
    memcpy(op->error + op->error_length, data, length);
    op->error_length += length;
    op->error[op->error_length] = '\0';
}


static void
op_release(struct net_op *op)
{
    if (op->secret_file[0] != '\0') {
        unlink(op->secret_file);
    }
    if (op->data_file[0] != '\0') {
        unlink(op->data_file);
    }
    free(op->data);
    memset(op, 0, sizeof *op);
}


/* The last line of the text which is not empty and not a marker, for the
 * message of a failure. */
static void
last_line(const char *text, size_t length, char *out, size_t size)
{
    size_t end = length;
    size_t start;

    out[0] = '\0';
    while (end > 0) {
        while (end > 0 && (text[end - 1] == '\n' || text[end - 1] == '\r')) {
            end--;
        }
        start = end;
        while (start > 0 && text[start - 1] != '\n') {
            start--;
        }
        if (end > start && strncmp(text + start, META_TAG, 7) != 0) {
            size_t n = end - start;

            if (strncmp(text + start, ERROR_TAG, 6) == 0) {
                start += 6;
                n -= 6;
            }
            if (n >= size) {
                n = size - 1;
            }
            memcpy(out, text + start, n);
            out[n] = '\0';

            return;
        }
        end = start;
    }
}


/* The reason of a failed job: the last line of its text, or if there is none
 * the last line of its error output. */
static void
failure_reason(const struct net_op *op, char *reason, size_t size)
{
    last_line(op->data != NULL ? op->data : "", op->length, reason, size);
    if (reason[0] == '\0') {
        last_line(op->error, op->error_length, reason, size);
    }
}


/* ---- The jobs ---- */

static const struct file_backend *
select_backend(void *context, const char *name);


void
net_init(struct net *net, struct buffer *buffer, struct file *file,
         net_message_fn message, net_loaded_fn loaded, void *context)
{
    memset(net, 0, sizeof *net);
    jobs_init(&net->jobs);
    net->buffer = buffer;
    net->file = file;
    net->message = message;
    net->loaded = loaded;
    net->context = context;
    file_set_backend_hook(select_backend, net);
    net->hooked = 1;
}


static const struct file_backend *
select_backend(void *context, const char *name)
{
    LMSB_UNUSED(context);
    if (remote_is_name(name) != 0) {
        return remote_backend();
    }

    return NULL;
}


void
net_set_buffers(struct net *net, const struct net_buffers *buffers)
{
    if (buffers == NULL) {
        net->buffers = NULL;

        return;
    }
    net->own = *buffers;
    net->buffers = &net->own;
}


void
net_free(struct net *net)
{
    size_t i;

    jobs_free(&net->jobs);
    for (i = 0; i < NET_OPS; i++) {
        if (net->op[i].kind != NET_FREE) {
            op_release(&net->op[i]);
        }
    }
    if (net->hooked != 0) {
        file_set_backend_hook(NULL, NULL);
        net->hooked = 0;
    }
}


size_t
net_active(const struct net *net)
{
    return jobs_active(&net->jobs);
}


void
net_poll(struct net *net)
{
    jobs_poll(&net->jobs, 0);
}


int
net_wait_ms(const struct net *net)
{
    return jobs_active(&net->jobs) != 0 ? POLL_MS : -1;
}


void
net_wait(struct net *net)
{
    while (jobs_active(&net->jobs) != 0) {
        jobs_poll(&net->jobs, -1);
    }
}


struct net_op *
net_op_new(struct net *net, enum net_kind kind, const char *label)
{
    size_t i;

    for (i = 0; i < NET_OPS; i++) {
        struct net_op *op = &net->op[i];

        if (op->kind == NET_FREE) {
            memset(op, 0, sizeof *op);
            op->net = net;
            op->kind = kind;
            op->file = net->file;
            op->changes = buffer_change_count(net->buffer);
            snprintf(op->label, sizeof op->label, "%s", label);

            return op;
        }
    }

    return NULL;
}


static void
op_output(void *context, int id, const char *data, size_t length)
{
    struct net_op *op = context;

    LMSB_UNUSED(id);
    if (op->memory_failed == 0 && op_append(op, data, length) != 0) {
        op->memory_failed = 1;
    }
}


/* The buffer and file which a job serves.  Returns nonzero if the buffer is
 * gone. */
static int
op_buffer(const struct net_op *op, struct buffer **buffer,
          struct file **file)
{
    const struct net *net = op->net;

    if (net->buffers == NULL) {
        *buffer = net->buffer;
        *file = op->file;

        return 0;
    }

    return net->buffers->lookup(net->buffers->context, op->target, buffer,
                                file);
}


/* Make a job serve the buffer which owns a file (with the table of buffers;
 * without it the job serves the one fixed buffer already). */
static void
op_set_target(struct net_op *op, const struct file *file)
{
    const struct net_buffers *hooks = op->net->buffers;
    struct buffer *buffer;
    struct file *found;

    if (hooks == NULL) {
        return;
    }
    op->target = hooks->owner(hooks->context, file);
    if (op_buffer(op, &buffer, &found) == 0) {
        op->changes = buffer_change_count(buffer);
    }
}


/* Whether the text of a job goes into a new buffer of its own. */
static int
op_is_text(const struct net_op *op)
{
    return op->kind == NET_URL || op->kind == NET_MAIL_LIST ||
        op->kind == NET_MAIL_FETCH;
}


/*
 * Put a text which arrived into its buffer.  Returns zero when it is there.
 * The text of a remote file goes into the buffer which was made for it; the
 * text of a URL or a message goes into a new scratch buffer which is shown.
 * The file of the buffer is left in op->file.
 */
static int
install_text(struct net_op *op, const char *bytes, size_t length)
{
    struct net *net = op->net;
    const struct net_buffers *hooks = net->buffers;
    struct buffer *buffer;
    struct file *file;
    char text[NET_MESSAGE];

    if (hooks != NULL && op_is_text(op) != 0) {
        op->target = hooks->create(hooks->context, op->label);
        if (op->target == 0) {
            snprintf(text, sizeof text, "%s: out of memory or too many "
                     "buffers.", op->label);
            tell(net, 1, text);

            return 1;
        }
    }
    if (op_buffer(op, &buffer, &file) != 0) {
        snprintf(text, sizeof text, "The buffer of %s was closed while it "
                 "was read; the text was not loaded.", op->label);
        tell(net, 1, text);

        return 1;
    }
    if (buffer_load_bytes(buffer, bytes, length) != 0) {
        snprintf(text, sizeof text, "%s: out of memory.", op->label);
        tell(net, 1, text);

        return 1;
    }
    op->file = file;
    if (hooks != NULL) {
        if (op_is_text(op) != 0) {
            hooks->show(hooks->context, op->target);
        }
        hooks->loaded(hooks->context, op->target);
    } else if (net->loaded != NULL) {
        net->loaded(net->context);
    }

    return 0;
}


/* Keep the name and the identity of a remote file in the file. */
static int
adopt_file(struct file *file, struct net *net, const char *name, int exists,
           unsigned long size, long modified)
{
    size_t length = strlen(name) + 1;
    char *copy = malloc(length);

    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, name, length);
    free(file->path);
    file->path = copy;
    memset(&file->identity, 0, sizeof file->identity);
    file->identity.exists = exists;
    file->identity.size = conv_i64(size);
    file->identity.modified.tv_sec = modified;
    file->saved_once = 0;
    file->backend = remote_backend();
    file->backend_context = net;

    return 0;
}


/* Read "B-META size mtime" at the start of the data.  Returns the length of
 * the line (with its line feed), or zero if it is not there. */
static size_t
parse_meta(const char *data, size_t length, unsigned long *size, long *time)
{
    const char *end = memchr(data, '\n', length);
    char line[96];
    size_t n;

    if (end == NULL || strncmp(data, META_TAG, 7) != 0) {
        return 0;
    }
    n = conv_size(end - data);
    if (n >= sizeof line) {
        return 0;
    }
    memcpy(line, data, n);
    line[n] = '\0';
    if (sscanf(line, "B-META %lu %ld", size, time) != 2) {
        return 0;
    }

    return n + 1;
}


static void
finish_open(struct net_op *op, int failed, char *text, size_t size)
{
    struct net *net = op->net;
    unsigned long bytes = 0;
    long modified = 0;
    size_t skip;

    if (failed != 0) {
        char reason[512];

        failure_reason(op, reason, sizeof reason);
        snprintf(text, size, "%s: %s", op->label,
                 reason[0] != '\0' ? reason : "the read failed");
        tell(net, 1, text);

        return;
    }
    if (op->data != NULL && op->length >= 6 &&
        memcmp(op->data, NEW_TAG, 6) == 0) {
        if (install_text(op, "", 0) == 0 &&
            adopt_file(op->file, net, op->label, 0, 0, 0) == 0) {
            snprintf(text, size, "%s: new file.", op->label);
            tell(net, 0, text);
        }

        return;
    }
    skip = op->data != NULL ? parse_meta(op->data, op->length, &bytes,
                                         &modified) : 0;
    if (skip == 0 || op->length - skip != bytes) {
        snprintf(text, size, "%s: the file ended early or changed while it "
                 "was read.", op->label);
        tell(net, 1, text);

        return;
    }
    if (install_text(op, op->data + skip, op->length - skip) == 0) {
        if (adopt_file(op->file, net, op->label, 1, bytes, modified) != 0) {
            snprintf(text, size, "%s: out of memory.", op->label);
            tell(net, 1, text);

            return;
        }
        snprintf(text, size, "Read %lu bytes from %s.", bytes, op->label);
        tell(net, 0, text);
    }
}


static void
finish_save(struct net_op *op, int failed, char *text, size_t size)
{
    struct net *net = op->net;
    struct buffer *buffer;
    struct file *file;
    unsigned long bytes = 0;
    long modified = 0;
    size_t skip;

    if (failed != 0 && op->data != NULL &&
        strstr(op->data, CHANGED_TAG) != NULL) {
        snprintf(text, size, "%s: the file was changed on the other computer "
                 "after it was read; not written.", op->label);
        tell(net, 1, text);

        return;
    }
    if (failed != 0) {
        char reason[512];

        failure_reason(op, reason, sizeof reason);
        snprintf(text, size, "%s: %s", op->label,
                 reason[0] != '\0' ? reason : "the write failed");
        tell(net, 1, text);

        return;
    }
    skip = op->data != NULL ? parse_meta(op->data, op->length, &bytes,
                                         &modified) : 0;
    if (skip != 0 && op_buffer(op, &buffer, &file) == 0 &&
        file->path != NULL && file->backend == remote_backend() &&
        strcmp(file->path, op->label) == 0) {
        memset(&file->identity, 0, sizeof file->identity);
        file->identity.exists = 1;
        file->identity.size = conv_i64(bytes);
        file->identity.modified.tv_sec = modified;
        file->saved_once = 1;
        if (buffer_change_count(buffer) == op->changes) {
            buffer_mark_saved(buffer);
        }
    }
    snprintf(text, size, "Wrote %lu bytes to %s.", bytes, op->label);
    tell(net, 0, text);
}


static void
op_done(void *context, int id, const struct job_result *result)
{
    struct net_op *op = context;
    char text[NET_MESSAGE];
    int failed = result->signaled != 0 || result->status != 0;

    LMSB_UNUSED(id);
    if (result->truncated != 0 || op->memory_failed != 0) {
        snprintf(text, sizeof text, "%s: the answer is too large or memory "
                 "is short.", op->label);
        tell(op->net, 1, text);
        op_release(op);

        return;
    }
    switch (op->kind) {
    case NET_REMOTE_OPEN:
        finish_open(op, failed, text, sizeof text);
        break;
    case NET_REMOTE_SAVE:
        finish_save(op, failed, text, sizeof text);
        break;
    case NET_URL:
    case NET_MAIL_LIST:
    case NET_MAIL_FETCH:
        if (failed != 0) {
            char reason[512];

            last_line(op->data != NULL ? op->data : "", op->length, reason,
                      sizeof reason);
            snprintf(text, sizeof text, "%s: %s", op->label,
                     reason[0] != '\0' ? reason : "the transfer failed");
            tell(op->net, 1, text);
        } else if (install_text(op, op->data != NULL ? op->data : "",
                                op->length) == 0) {
            snprintf(text, sizeof text, "Read %zu bytes from %s.", op->length,
                     op->label);
            tell(op->net, 0, text);
        }
        break;
    case NET_FREE:
    default:
        break;
    }
    op_release(op);
}


void
net_op_drop(struct net_op *op)
{
    op_release(op);
}


int
net_op_run(struct net_op *op, const char *shell, char *message, size_t size)
{
    struct job_spec spec;

    memset(&spec, 0, sizeof spec);
    spec.shell = shell;
    spec.output = op_output;
    if (op->kind == NET_REMOTE_OPEN || op->kind == NET_REMOTE_SAVE) {
        spec.error_output = op_error_output;
    }
    spec.done = op_done;
    spec.context = op;
    op->job = jobs_start(&op->net->jobs, &spec, message, size);
    if (op->job == 0) {
        op_release(op);

        return 1;
    }

    return 0;
}


/* ---- Names ---- */

int
remote_is_name(const char *name)
{
    return strncmp(name, "/ssh:", 5) == 0 && strchr(name + 5, ':') != NULL;
}


/* Whether a host is made of the characters which are safe in an ssh
 * command: no dash first, no blank, no quote. */
static int
host_is_safe(const char *host)
{
    size_t i;

    if (host[0] == '\0' || host[0] == '-' || host[0] == '@') {
        return 0;
    }
    for (i = 0; host[i] != '\0'; i++) {
        unsigned char c = conv_uchar(host[i]);

        if (isalnum(c) == 0 && c != '.' && c != '_' && c != '-' &&
            c != '@' && c != '+') {
            return 0;
        }
    }

    return 1;
}


int
remote_parse(const char *name, char *host, size_t host_size, char *path,
             size_t path_size, char *message, size_t message_size)
{
    const char *colon;
    size_t length;

    if (remote_is_name(name) == 0) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    length = conv_size(colon - (name + 5));
    if (length >= host_size || length >= HOST_MAX) {
        snprintf(message, message_size, "%s: the host name is too long.",
                 name);

        return 1;
    }
    memcpy(host, name + 5, length);
    host[length] = '\0';
    if (host_is_safe(host) == 0) {
        snprintf(message, message_size, "%s: the host is not good (letters, "
                 "digits and . _ - @ + only, no dash first).", name);

        return 1;
    }
    if (colon[1] == '\0' || strlen(colon + 1) >= path_size) {
        snprintf(message, message_size, "%s: there is no path, or it is too "
                 "long.", name);

        return 1;
    }
    snprintf(path, path_size, "%s", colon + 1);

    return 0;
}


/* Quote a text for a shell into a block from malloc.  Returns NULL if
 * memory is short. */
static char *
quote_alloc(const char *text)
{
    size_t size = strlen(text) * 4 + 8;
    char *out = malloc(size);

    if (out != NULL && net_quote(text, out, size) != 0) {
        free(out);
        out = NULL;
    }

    return out;
}


/* The line for sh which runs a script on a host, with an optional file to
 * read from, in a block from malloc (NULL if memory is short).  The script is
 * quoted for the shell on the other end, and that again for the local shell. */
static char *
ssh_line(const char *host, const char *script, const char *input)
{
    char *quoted_script = quote_alloc(script);
    char *remote = NULL;
    char *quoted_remote = NULL;
    char *quoted_input = NULL;
    char *line = NULL;
    size_t size;

    if (quoted_script == NULL) {
        return NULL;
    }
    size = strlen(quoted_script) + 16;
    remote = malloc(size);
    if (remote == NULL) {
        free(quoted_script);

        return NULL;
    }
    snprintf(remote, size, "sh -c %s", quoted_script);
    quoted_remote = quote_alloc(remote);
    if (input != NULL) {
        quoted_input = quote_alloc(input);
    }
    if (quoted_remote != NULL && (input == NULL || quoted_input != NULL)) {
        size = strlen(quoted_remote) + strlen(host) + PATH_MAX * 4 + 128;
        line = malloc(size);
        if (line != NULL && input != NULL) {
            snprintf(line, size, "exec ssh " SSH_OPTIONS " -- %s %s < %s",
                     host, quoted_remote, quoted_input);
        } else if (line != NULL) {
            snprintf(line, size, "exec ssh " SSH_OPTIONS " -- %s %s", host,
                     quoted_remote);
        }
    }
    free(quoted_script);
    free(remote);
    free(quoted_remote);
    free(quoted_input);

    return line;
}


static int
need_ssh(char *message, size_t size)
{
    if (net_have_program("ssh") == 0) {
        snprintf(message, size, "The program ssh is not installed (package "
                 "openssh-client; see scripts/prereqs.list).");

        return 1;
    }

    return 0;
}


int
remote_open(struct net *net, const char *name, char *message, size_t size)
{
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char script[SCRIPT_MAX];
    char *line;
    struct net_op *op;
    int result;

    message[0] = '\0';
    if (remote_parse(name, host, sizeof host, path, sizeof path, message,
                     size) != 0 || need_ssh(message, size) != 0) {
        return 1;
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", name);

        return 1;
    }
    snprintf(script, sizeof script, read_script, quoted);
    line = ssh_line(host, script, NULL);
    if (line == NULL) {
        snprintf(message, size, "%s: out of memory.", name);

        return 1;
    }
    op = net_op_new(net, NET_REMOTE_OPEN, name);
    if (op == NULL) {
        free(line);
        snprintf(message, size, "Too many network jobs are running.");

        return 1;
    }
    op_set_target(op, net->file);
    result = net_op_run(op, line, message, size);
    free(line);

    return result;
}


/* ---- The back end of the file layer ---- */

static enum files_status
backend_open(void *context, struct file *file, const char *name,
             char *message, size_t size)
{
    struct net *net = context;
    char text[NET_MESSAGE];

    if (net->buffers != NULL ? net->buffers->owner(net->buffers->context,
                                                   file) == 0 :
        net->file != file) {
        snprintf(message, size, "%s: this file cannot be remote.", name);

        return FILES_ERROR;
    }
    if (remote_open(net, name, text, sizeof text) != 0) {
        snprintf(message, size, "%s", text);

        return FILES_ERROR;
    }
    snprintf(message, size, "Reading %s in the background.", name);

    return FILES_PENDING;
}


static enum files_status
backend_set_path(void *context, struct file *file, const char *name,
                 char *message, size_t size)
{
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];

    if (remote_parse(name, host, sizeof host, path, sizeof path, message,
                     size) != 0) {
        return FILES_ERROR;
    }
    if (adopt_file(file, context, name, 0, 0, 0) != 0) {
        snprintf(message, size, "%s: out of memory.", name);

        return FILES_ERROR;
    }

    return FILES_OK;
}


static enum files_status
backend_save(void *context, struct file *file, int force, char *message,
             size_t size)
{
    struct net *net = context;
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char expect[64];
    char script[SCRIPT_MAX];
    char *line;
    struct net_op *op;
    size_t i;
    int fd;

    for (i = 0; i < NET_OPS; i++) {
        if (net->op[i].kind == NET_REMOTE_SAVE) {
            snprintf(message, size, "A remote save is already running.");

            return FILES_ERROR;
        }
    }
    if (remote_parse(file->path, host, sizeof host, path, sizeof path,
                     message, size) != 0 || need_ssh(message, size) != 0) {
        return FILES_ERROR;
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", file->path);

        return FILES_ERROR;
    }
    if (file->identity.exists != 0) {
        snprintf(expect, sizeof expect, "%ld %ld",
                 conv_long(file->identity.size),
                 conv_long(file->identity.modified.tv_sec));
    } else {
        snprintf(expect, sizeof expect, "none");
    }
    snprintf(script, sizeof script, save_script, quoted,
             force == 0 ? 1 : 0, expect,
             file->backup != 0 && file->saved_once == 0 ? 1 : 0);
    op = net_op_new(net, NET_REMOTE_SAVE, file->path);
    if (op == NULL) {
        snprintf(message, size, "Too many network jobs are running.");

        return FILES_ERROR;
    }
    op->file = file;
    op_set_target(op, file);
    fd = make_temp(op->data_file, sizeof op->data_file);
    if (fd < 0 || buffer_save_fd(file->buffer, fd) != 0 || close(fd) != 0) {
        if (fd >= 0) {
            close(fd);
        }
        net_op_drop(op);
        snprintf(message, size, "%s: cannot make the temporary file.",
                 file->path);

        return FILES_ERROR;
    }
    line = ssh_line(host, script, op->data_file);
    if (line == NULL) {
        net_op_drop(op);
        snprintf(message, size, "%s: out of memory.", file->path);

        return FILES_ERROR;
    }
    fd = net_op_run(op, line, message, size);
    free(line);
    if (fd != 0) {
        return FILES_ERROR;
    }
    snprintf(message, size, "Writing %s in the background.", file->path);

    return FILES_PENDING;
}


static const struct file_backend backend = {
    backend_open,
    backend_set_path,
    backend_save
};


const struct file_backend *
remote_backend(void)
{
    return &backend;
}
