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

/* The control server.  See ide.h and docs/IDE-PROTOCOL.txt. */

#define _POSIX_C_SOURCE 200809L

#include "ide.h"

#include "editor.h"
#include "macro_lang.h"
#include "macro_marks.h"
#include "filebuf.h"
#include "conv.h"
#include "oserr.h"
#include "unused.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define PROTOCOL_VERSION 2
#define READ_CHUNK 65536
#define READ_PER_POLL 262144
#define FIELDS_MAX 16
#define KEY_MAX 24
#define ID_MAX 100


/* ---- A growing text for the answers ---- */

struct sb {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
sb_free(struct sb *sb)
{
    free(sb->data);
    memset(sb, 0, sizeof *sb);
}


static void
sb_add(struct sb *sb, const char *bytes, size_t length)
{
    if (sb->failed != 0) {
        return;
    }
    if (sb->length + length + 1 > sb->capacity) {
        size_t wanted = sb->capacity != 0 ? sb->capacity : 256;
        char *grown;

        while (wanted < sb->length + length + 1) {
            wanted *= 2;
        }
        grown = realloc(sb->data, wanted);
        if (grown == NULL) {
            sb->failed = 1;

            return;
        }
        sb->data = grown;
        sb->capacity = wanted;
    }
    memcpy(sb->data + sb->length, bytes, length);
    sb->length += length;
    sb->data[sb->length] = '\0';
}


static void
sb_puts(struct sb *sb, const char *text)
{
    sb_add(sb, text, strlen(text));
}


static void
sb_printf(struct sb *sb, const char *format, ...)
{
    char text[128];
    va_list arguments;
    int n;

    va_start(arguments, format);
    n = vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    if (n > 0 && conv_size(n) < sizeof text) {
        sb_add(sb, text, conv_size(n));
    }
}


/* Write bytes as the inside of a JSON string.  A byte which is not part of a
 * valid UTF-8 sequence becomes U+FFFD. */
static void
sb_json(struct sb *sb, const char *bytes, size_t length)
{
    size_t offset = 0;

    while (offset < length) {
        uint32_t code = 0;
        size_t n = buffer_decode(bytes, length, offset, &code);

        if (n == 0) {
            break;
        }
        if (n == 1 && code >= 0x80) {
            sb_puts(sb, "\xef\xbf\xbd");
        } else if (n == 1 && code == '"') {
            sb_puts(sb, "\\\"");
        } else if (n == 1 && code == '\\') {
            sb_puts(sb, "\\\\");
        } else if (n == 1 && code == '\n') {
            sb_puts(sb, "\\n");
        } else if (n == 1 && code == '\r') {
            sb_puts(sb, "\\r");
        } else if (n == 1 && code == '\t') {
            sb_puts(sb, "\\t");
        } else if (n == 1 && code < 0x20) {
            sb_printf(sb, "\\u%04x", conv_uint(code));
        } else {
            sb_add(sb, bytes + offset, n);
        }
        offset += n;
    }
}


/* A key, a colon and a string value, with a comma before. */
static void
sb_string_field(struct sb *sb, const char *key, const char *text)
{
    sb_printf(sb, ",\"%s\":\"", key);
    sb_json(sb, text, strlen(text));
    sb_puts(sb, "\"");
}


static void
sb_number_field(struct sb *sb, const char *key, unsigned long long number)
{
    sb_printf(sb, ",\"%s\":%llu", key, number);
}


static void
sb_bool_field(struct sb *sb, const char *key, int value)
{
    sb_printf(sb, ",\"%s\":%s", key, value != 0 ? "true" : "false");
}


/* ---- Reading a request ---- */

enum jtype {
    J_NONE,
    J_STRING,
    J_INT,
    J_BOOL,
    J_NULL
};

struct jfield {
    char key[KEY_MAX];
    enum jtype type;
    char *text;
    size_t length;
    long long number;
};

struct request {
    struct jfield field[FIELDS_MAX];
    size_t count;
    char id[ID_MAX];
};


static void
request_free(struct request *request)
{
    size_t i;

    for (i = 0; i < request->count; i++) {
        free(request->field[i].text);
    }
    memset(request, 0, sizeof *request);
}


static void
skip_blanks(const char **p, const char *end)
{
    while (*p < end && (**p == ' ' || **p == '\t' || **p == '\r')) {
        (*p)++;
    }
}


static int
hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}


/* Read four hex digits.  Returns the value, or -1. */
static long
read_hex4(const char *p, const char *end)
{
    long value = 0;
    int i;

    if (end - p < 4) {
        return -1;
    }
    for (i = 0; i < 4; i++) {
        int digit = hex_value(p[i]);

        if (digit < 0) {
            return -1;
        }
        value = value * 16 + digit;
    }

    return value;
}


/* Write a code point as UTF-8; returns the number of bytes. */
static size_t
put_utf8(char *out, unsigned long code)
{
    if (code < 0x80) {
        out[0] = conv_char(conv_i64(code));

        return 1;
    }
    if (code < 0x800) {
        out[0] = conv_char(conv_i64(0xc0 | (code >> 6)));
        out[1] = conv_char(0x80 | (code & 0x3f));

        return 2;
    }
    if (code < 0x10000) {
        out[0] = conv_char(conv_i64(0xe0 | (code >> 12)));
        out[1] = conv_char(0x80 | ((code >> 6) & 0x3f));
        out[2] = conv_char(0x80 | (code & 0x3f));

        return 3;
    }
    out[0] = conv_char(conv_i64(0xf0 | (code >> 18)));
    out[1] = conv_char(0x80 | ((code >> 12) & 0x3f));
    out[2] = conv_char(0x80 | ((code >> 6) & 0x3f));
    out[3] = conv_char(0x80 | (code & 0x3f));

    return 4;
}


/* Read a string which starts after its opening quote.  The decoded bytes
 * (with a NUL after them) are returned in a block from malloc.  Returns
 * zero, or nonzero with a reason. */
static int
read_string(const char **p, const char *end, char **text, size_t *length,
            const char **reason)
{
    char *out = malloc(conv_size(end - *p) + 1);
    size_t used = 0;

    if (out == NULL) {
        *reason = "out of memory";

        return 1;
    }
    while (*p < end && **p != '"') {
        char c = **p;

        (*p)++;
        if (c != '\\') {
            out[used] = c;
            used++;
            continue;
        }
        if (*p >= end) {
            break;
        }
        c = **p;
        (*p)++;
        switch (c) {
        case 'n':
            out[used] = '\n';
            used++;
            break;
        case 't':
            out[used] = '\t';
            used++;
            break;
        case 'r':
            out[used] = '\r';
            used++;
            break;
        case 'b':
            out[used] = '\b';
            used++;
            break;
        case 'f':
            out[used] = '\f';
            used++;
            break;
        case '"':
        case '\\':
        case '/':
            out[used] = c;
            used++;
            break;
        case 'u': {
            long code = read_hex4(*p, end);

            if (code < 0) {
                free(out);
                *reason = "bad \\u escape";

                return 1;
            }
            *p += 4;
            if (code >= 0xd800 && code < 0xdc00) {
                long low = -1;

                if (end - *p >= 6 && (*p)[0] == '\\' && (*p)[1] == 'u') {
                    low = read_hex4(*p + 2, end);
                }
                if (low < 0xdc00 || low > 0xdfff) {
                    free(out);
                    *reason = "a lone surrogate in a \\u escape";

                    return 1;
                }
                *p += 6;
                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            } else if (code >= 0xdc00 && code < 0xe000) {
                free(out);
                *reason = "a lone surrogate in a \\u escape";

                return 1;
            }
            used += put_utf8(out + used, conv_ulong(code));
            break;
        }
        default:
            free(out);
            *reason = "bad escape in a string";

            return 1;
        }
    }
    if (*p >= end) {
        free(out);
        *reason = "a string is not closed";

        return 1;
    }
    (*p)++;
    out[used] = '\0';
    *text = out;
    *length = used;

    return 0;
}


/* Read a request: one object whose values are strings, integers, booleans or
 * null.  Returns nonzero, with a reason, if it is not. */
static int
parse_request(const char *line, size_t length, struct request *request,
              const char **reason)
{
    const char *p = line;
    const char *end = line + length;

    memset(request, 0, sizeof *request);
    skip_blanks(&p, end);
    if (p >= end || *p != '{') {
        *reason = "a request is one JSON object";

        return 1;
    }
    p++;
    skip_blanks(&p, end);
    if (p < end && *p == '}') {
        p++;
    } else {
        while (1) {
            struct jfield *field;
            char *key = NULL;
            size_t key_length = 0;

            skip_blanks(&p, end);
            if (p >= end || *p != '"') {
                *reason = "a key must be a string";

                return 1;
            }
            p++;
            if (read_string(&p, end, &key, &key_length, reason) != 0) {
                return 1;
            }
            if (request->count >= FIELDS_MAX || key_length >= KEY_MAX) {
                free(key);
                *reason = "too many fields or a key which is too long";

                return 1;
            }
            field = &request->field[request->count];
            memcpy(field->key, key, key_length + 1);
            free(key);
            request->count++;
            skip_blanks(&p, end);
            if (p >= end || *p != ':') {
                *reason = "a colon is missing";

                return 1;
            }
            p++;
            skip_blanks(&p, end);
            if (p >= end) {
                *reason = "a value is missing";

                return 1;
            }
            if (*p == '"') {
                p++;
                if (read_string(&p, end, &field->text, &field->length,
                                reason) != 0) {
                    return 1;
                }
                field->type = J_STRING;
            } else if (*p == '-' || (*p >= '0' && *p <= '9')) {
                char *stop;
                size_t digits = strspn(p, "-0123456789");

                if (digits > 18 || p + digits > end ||
                    (p + digits < end && (p[digits] == '.' ||
                                          p[digits] == 'e' ||
                                          p[digits] == 'E'))) {
                    *reason = "numbers must be integers of at most 18 digits";

                    return 1;
                }
                field->number = strtoll(p, &stop, 10);
                if (stop != p + digits) {
                    *reason = "a number is not good";

                    return 1;
                }
                field->type = J_INT;
                p += digits;
            } else if (end - p >= 4 && strncmp(p, "true", 4) == 0) {
                field->type = J_BOOL;
                field->number = 1;
                p += 4;
            } else if (end - p >= 5 && strncmp(p, "false", 5) == 0) {
                field->type = J_BOOL;
                field->number = 0;
                p += 5;
            } else if (end - p >= 4 && strncmp(p, "null", 4) == 0) {
                field->type = J_NULL;
                p += 4;
            } else {
                *reason = "a value must be a string, an integer, true, false "
                    "or null";

                return 1;
            }
            skip_blanks(&p, end);
            if (p < end && *p == ',') {
                p++;
                continue;
            }
            if (p < end && *p == '}') {
                p++;
                break;
            }
            *reason = "a comma or a closing brace is missing";

            return 1;
        }
    }
    skip_blanks(&p, end);
    if (p != end) {
        *reason = "text after the object";

        return 1;
    }

    return 0;
}


static const struct jfield *
find_field(const struct request *request, const char *key)
{
    size_t i;

    for (i = 0; i < request->count; i++) {
        if (strcmp(request->field[i].key, key) == 0) {
            return &request->field[i];
        }
    }

    return NULL;
}


/* The id of the request as the text to put into the answer: a number or a
 * string in quotes.  An empty text when there is none or it is not good. */
static int
make_id(const struct request *request, char *id, size_t size)
{
    const struct jfield *field = find_field(request, "id");

    id[0] = '\0';
    if (field == NULL) {
        return 0;
    }
    if (field->type == J_INT) {
        snprintf(id, size, "%lld", field->number);

        return 0;
    }
    if (field->type == J_STRING && field->length < 40) {
        struct sb sb;

        memset(&sb, 0, sizeof sb);
        sb_puts(&sb, "\"");
        sb_json(&sb, field->text, field->length);
        sb_puts(&sb, "\"");
        if (sb.failed == 0 && sb.length < size) {
            memcpy(id, sb.data, sb.length + 1);
        }
        sb_free(&sb);

        return 0;
    }

    return 1;
}


/* An integer argument.  A field which is missing gives the default when
 * "required" is zero.  Returns nonzero with a sentence in "error". */
static int
int_arg(const struct request *request, const char *key, int required,
        long long fallback, long long *value, char *error, size_t size)
{
    const struct jfield *field = find_field(request, key);

    if (field == NULL || field->type == J_NULL) {
        if (required != 0) {
            snprintf(error, size, "The field \"%s\" is needed.", key);

            return 1;
        }
        *value = fallback;

        return 0;
    }
    if (field->type != J_INT) {
        snprintf(error, size, "The field \"%s\" must be an integer.", key);

        return 1;
    }
    *value = field->number;

    return 0;
}


static int
position_arg(const struct request *request, const char *line_key,
             const char *offset_key, size_t *line, size_t *offset, char *error,
             size_t size)
{
    long long l = 0;
    long long o = 0;

    if (int_arg(request, line_key, 1, 0, &l, error, size) != 0 ||
        int_arg(request, offset_key, 1, 0, &o, error, size) != 0) {
        return 1;
    }
    if (l < 0 || o < 0) {
        snprintf(error, size, "A line or offset is negative.");

        return 1;
    }
    *line = conv_size(l);
    *offset = conv_size(o);

    return 0;
}


/* A string argument.  The text may hold NUL bytes, so the length is given. */
static int
string_arg(const struct request *request, const char *key, int required,
           const char **text, size_t *length, char *error, size_t size)
{
    const struct jfield *field = find_field(request, key);

    if (field == NULL || field->type == J_NULL) {
        if (required != 0) {
            snprintf(error, size, "The field \"%s\" is needed.", key);

            return 1;
        }
        *text = "";
        *length = 0;

        return 0;
    }
    if (field->type != J_STRING) {
        snprintf(error, size, "The field \"%s\" must be a string.", key);

        return 1;
    }
    *text = field->text;
    *length = field->length;

    return 0;
}


static int
bool_arg(const struct request *request, const char *key, int *value,
         char *error, size_t size)
{
    const struct jfield *field = find_field(request, key);

    *value = 0;
    if (field == NULL || field->type == J_NULL) {
        return 0;
    }
    if (field->type != J_BOOL) {
        snprintf(error, size, "The field \"%s\" must be true or false.", key);

        return 1;
    }
    *value = field->number != 0;

    return 0;
}


/* ---- The clients ---- */

static void
client_close(struct ide_client *client)
{
    if (client->fd >= 0) {
        close(client->fd);
    }
    free(client->in);
    free(client->out);
    free(client->subscribed);
    memset(client, 0, sizeof *client);
    client->fd = -1;
}


/* Queue bytes for a client.  A client whose queue would pass the limit is
 * cut off: it does not read. */
static void
client_queue(struct ide_client *client, const char *bytes, size_t length)
{
    size_t pending = client->out_length - client->out_sent;

    if (client->dead != 0) {
        return;
    }
    if (pending + length > IDE_OUT_MAX) {
        client->dead = 1;

        return;
    }
    if (client->out_sent == client->out_length) {
        client->out_sent = 0;
        client->out_length = 0;
    }
    if (client->out_length + length > client->out_capacity) {
        size_t wanted = client->out_capacity != 0 ? client->out_capacity
            : 1024;
        char *grown;

        while (wanted < client->out_length + length) {
            wanted *= 2;
        }
        grown = realloc(client->out, wanted);
        if (grown == NULL) {
            client->dead = 1;

            return;
        }
        client->out = grown;
        client->out_capacity = wanted;
    }
    memcpy(client->out + client->out_length, bytes, length);
    client->out_length += length;
}


/* Write what fits.  Never waits. */
static void
client_flush(struct ide_client *client)
{
    while (client->dead == 0 && client->out_sent < client->out_length) {
        ssize_t n = send(client->fd, client->out + client->out_sent,
                         client->out_length - client->out_sent,
                         MSG_NOSIGNAL);

        if (n > 0) {
            client->out_sent += conv_size(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && oserr_would_block(errno) != 0) {
            return;
        } else {
            client->dead = 1;
        }
    }
}


/* ---- The socket ---- */

/* Call bind or connect with a path of any length: a path which does not fit
 * the address is used from its directory with the name alone. */
static int
unix_call(int fd, const char *path, int connect_it)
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

    memset(&address, 0, sizeof address);
    address.un.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof address.un.sun_path) {
        const char *slash = strrchr(path, '/');
        size_t length;

        if (slash == NULL || slash == path ||
            strlen(slash + 1) >= sizeof address.un.sun_path) {
            errno = ENAMETOOLONG;

            return -1;
        }
        length = conv_size(slash - path);
        if (length >= sizeof directory) {
            errno = ENAMETOOLONG;

            return -1;
        }
        memcpy(directory, path, length);
        directory[length] = '\0';
        name = slash + 1;
        home = open(".", O_RDONLY | O_DIRECTORY);
        if (home < 0 || chdir(directory) != 0) {
            saved = errno;
            if (home >= 0) {
                close(home);
            }
            errno = saved;

            return -1;
        }
    }
    memcpy(address.un.sun_path, name, strlen(name) + 1);
    if (connect_it != 0) {
        result = connect(fd, &address.sa, sizeof address);
    } else {
        result = bind(fd, &address.sa, sizeof address);
    }
    saved = errno;
    if (home >= 0) {
        if (fchdir(home) != 0 && result == 0) {
            result = -1;
            saved = errno;
        }
        close(home);
    }
    errno = saved;

    return result;
}


int
ide_connect(const char *path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0) {
        return -1;
    }
    if (unix_call(fd, path, 1) != 0) {
        int saved = errno;

        close(fd);
        errno = saved;

        return -1;
    }

    return fd;
}


static int
make_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL);

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
        return 1;
    }

    return 0;
}


int
ide_default_path(char *path, size_t size)
{
    const char *fixed = getenv("LMSB_SOCKET");
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const char *temporary = getenv("TMPDIR");
    int n;

    if (fixed != NULL && fixed[0] != '\0') {
        n = snprintf(path, size, "%s", fixed);
    } else if (runtime != NULL && runtime[0] == '/') {
        n = snprintf(path, size, "%s/lmsb-%ld.sock", runtime,
                     conv_long(getpid()));
    } else {
        n = snprintf(path, size, "%s/lmsb-%ld-%ld.sock",
                     temporary != NULL && temporary[0] == '/' ? temporary
                     : "/tmp", conv_long(getuid()), conv_long(getpid()));
    }

    return n < 0 || conv_size(n) >= size;
}


void
ide_init(struct ide *ide, struct editor *editor)
{
    size_t i;

    memset(ide, 0, sizeof *ide);
    ide->editor = editor;
    ide->listen_fd = -1;
    for (i = 0; i < IDE_CLIENTS; i++) {
        ide->client[i].fd = -1;
    }
}


int
ide_running(const struct ide *ide)
{
    return ide->listen_fd >= 0;
}


size_t
ide_clients(const struct ide *ide)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < IDE_CLIENTS; i++) {
        if (ide->client[i].fd >= 0) {
            count++;
        }
    }

    return count;
}


int
ide_wait_ms(const struct ide *ide)
{
    return ide->listen_fd >= 0 ? IDE_POLL_MS : -1;
}


/* ---- The records of the buffers ---- */

/* What the server knows of one buffer of the table. */
struct ide_buffer {
    struct ide *ide;
    int id;
    struct buffer *buffer;
    unsigned long version;
    size_t last_end_line;       /* The end of the last inserted text. */
    size_t last_end_offset;
};


static struct ide_buffer *
find_record(const struct ide *ide, int id)
{
    size_t i;

    for (i = 0; i < ide->tracked_count; i++) {
        if (ide->tracked[i]->id == id) {
            return ide->tracked[i];
        }
    }

    return NULL;
}


/* Whether a client has asked to hear about a buffer. */
static int
client_hears(const struct ide_client *client, int id)
{
    size_t i;

    if (client->fd < 0 || client->dead != 0) {
        return 0;
    }
    if (client->subscribed_all != 0) {
        return 1;
    }
    for (i = 0; i < client->subscribed_count; i++) {
        if (client->subscribed[i] == id) {
            return 1;
        }
    }

    return 0;
}


/* Whether any client hears about a buffer. */
static int
anyone_hears(const struct ide *ide, int id)
{
    size_t i;

    for (i = 0; i < IDE_CLIENTS; i++) {
        if (client_hears(&ide->client[i], id) != 0) {
            return 1;
        }
    }

    return 0;
}


/* Queue an event for the clients which hear about a buffer (or, with "all"
 * not zero, for the clients which hear about every buffer). */
static void
send_event(struct ide *ide, int id, int all, const struct sb *sb)
{
    size_t i;

    if (sb->failed != 0) {
        return;
    }
    for (i = 0; i < IDE_CLIENTS; i++) {
        struct ide_client *client = &ide->client[i];

        if (all != 0 ? (client->fd >= 0 && client->subscribed_all != 0) :
            client_hears(client, id) != 0) {
            client_queue(client, sb->data, sb->length);
        }
    }
}


/* Take a buffer out of the list of one client.  Returns nonzero if it was
 * in the list. */
static int
client_forget(struct ide_client *client, int id)
{
    size_t i;

    for (i = 0; i < client->subscribed_count; i++) {
        if (client->subscribed[i] == id) {
            client->subscribed_count--;
            client->subscribed[i] = client->subscribed[
                client->subscribed_count];

            return 1;
        }
    }

    return 0;
}


/* Add a buffer to the list of one client.  Returns nonzero if the list is
 * full or memory is short. */
static int
client_listen(struct ide_client *client, int id)
{
    int *grown;

    if (client_hears(client, id) != 0) {
        return 0;
    }
    if (client->subscribed_count >= IDE_SUBSCRIPTIONS) {
        return 1;
    }
    grown = realloc(client->subscribed, (client->subscribed_count + 1) *
                    sizeof client->subscribed[0]);
    if (grown == NULL) {
        return 1;
    }
    client->subscribed = grown;
    client->subscribed[client->subscribed_count] = id;
    client->subscribed_count++;

    return 0;
}


/* Tell the subscribed clients of a change of a buffer. */
static void
ide_observe(void *context, const struct change *change)
{
    struct ide_buffer *record = context;
    struct ide *ide = record->ide;
    struct sb sb;

    record->version++;
    if (change->kind == CHANGE_INSERT) {
        record->last_end_line = change->end_line;
        record->last_end_offset = change->end_offset;
    }
    if (anyone_hears(ide, record->id) == 0) {
        return;
    }
    memset(&sb, 0, sizeof sb);
    sb_puts(&sb, "{\"event\":\"change\"");
    sb_number_field(&sb, "buffer", conv_ull(record->id));
    sb_number_field(&sb, "version", record->version);
    if (change->kind == CHANGE_RESET) {
        sb_string_field(&sb, "kind", "reset");
        sb_number_field(&sb, "lines", buffer_line_count(record->buffer));
    } else {
        sb_string_field(&sb, "kind",
                        change->kind == CHANGE_INSERT ? "insert" : "delete");
        sb_number_field(&sb, "line", change->line);
        sb_number_field(&sb, "offset", change->offset);
        sb_number_field(&sb, "end_line", change->end_line);
        sb_number_field(&sb, "end_offset", change->end_offset);
        sb_puts(&sb, ",\"text\":\"");
        sb_json(&sb, change->bytes != NULL ? change->bytes : "",
                change->bytes != NULL ? change->length : 0);
        sb_puts(&sb, "\"");
    }
    sb_puts(&sb, "}\n");
    send_event(ide, record->id, 0, &sb);
    sb_free(&sb);
}


/* Start to follow a buffer.  Returns nonzero if memory is short or the buffer
 * has no room for another observer. */
static int
track(struct ide *ide, struct bufent *entry)
{
    struct ide_buffer *record;

    if (ide->tracked_count >= ide->tracked_capacity) {
        size_t wanted = ide->tracked_capacity != 0 ?
            ide->tracked_capacity * 2 : 8;
        struct ide_buffer **grown = realloc(ide->tracked, wanted *
                                            sizeof ide->tracked[0]);

        if (grown == NULL) {
            return 1;
        }
        ide->tracked = grown;
        ide->tracked_capacity = wanted;
    }
    record = calloc(1, sizeof *record);
    if (record == NULL) {
        return 1;
    }
    record->ide = ide;
    record->id = entry->id;
    record->buffer = entry->buffer;
    if (buffer_add_observer(entry->buffer, ide_observe, record) != 0) {
        free(record);

        return 1;
    }
    ide->tracked[ide->tracked_count] = record;
    ide->tracked_count++;

    return 0;
}


/*
 * Make the records agree with the table of buffers.  A record whose buffer is
 * gone is dropped without touching the buffer, which is freed already, and a
 * buffer without a record gets one.  With "announce" the clients are told:
 * "buffer_closed" for those which heard about the buffer, "buffer_opened" for
 * those which hear about all.  Returns nonzero if a buffer could not be
 * followed.
 */
static int
sync_records(struct ide *ide, int announce)
{
    struct bufferlist *list = &ide->editor->buffers;
    size_t i = 0;
    int failed = 0;

    while (i < ide->tracked_count) {
        struct ide_buffer *record = ide->tracked[i];
        struct bufent *entry = bufferlist_find_id(list, record->id);

        if (entry != NULL && entry->buffer == record->buffer) {
            i++;
            continue;
        }
        if (announce != 0) {
            struct sb sb;
            size_t c;

            memset(&sb, 0, sizeof sb);
            sb_puts(&sb, "{\"event\":\"buffer_closed\"");
            sb_number_field(&sb, "buffer", conv_ull(record->id));
            sb_puts(&sb, "}\n");
            send_event(ide, record->id, 0, &sb);
            sb_free(&sb);
            for (c = 0; c < IDE_CLIENTS; c++) {
                client_forget(&ide->client[c], record->id);
            }
        }
        free(record);
        ide->tracked_count--;
        ide->tracked[i] = ide->tracked[ide->tracked_count];
    }
    for (i = 0; i < bufferlist_count(list); i++) {
        struct bufent *entry = bufferlist_at(list, i);

        if (find_record(ide, entry->id) != NULL) {
            continue;
        }
        if (track(ide, entry) != 0) {
            failed = 1;
            continue;
        }
        if (announce != 0) {
            struct sb sb;

            memset(&sb, 0, sizeof sb);
            sb_puts(&sb, "{\"event\":\"buffer_opened\"");
            sb_number_field(&sb, "buffer", conv_ull(entry->id));
            sb_string_field(&sb, "name", entry->name);
            sb_puts(&sb, "}\n");
            send_event(ide, entry->id, 1, &sb);
            sb_free(&sb);
        }
    }

    return failed;
}


void
ide_sync(struct ide *ide)
{
    if (ide->listen_fd >= 0) {
        sync_records(ide, 1);
    }
}


static void
teardown(struct ide *ide)
{
    size_t i;

    for (i = 0; i < IDE_CLIENTS; i++) {
        client_close(&ide->client[i]);
    }
    if (ide->editor != NULL) {
        sync_records(ide, 0);
    }
    for (i = 0; i < ide->tracked_count; i++) {
        buffer_remove_observer(ide->tracked[i]->buffer, ide_observe,
                               ide->tracked[i]);
        free(ide->tracked[i]);
    }
    free(ide->tracked);
    ide->tracked = NULL;
    ide->tracked_count = 0;
    ide->tracked_capacity = 0;
    if (ide->listen_fd >= 0) {
        close(ide->listen_fd);
        ide->listen_fd = -1;
        unlink(ide->path);
    }
    ide->path[0] = '\0';
    ide->stop_requested = 0;
}


void
ide_stop(struct ide *ide)
{
    if (ide->listen_fd < 0) {
        return;
    }
    if (ide->handling != 0) {
        ide->stop_requested = 1;

        return;
    }
    teardown(ide);
}


int
ide_start(struct ide *ide, const char *path, char *message, size_t size)
{
    char chosen[PATH_MAX];
    int fd;
    mode_t old_mask;
    int result;
    int saved;

    if (ide->listen_fd >= 0) {
        snprintf(message, size, "The control server runs already on %s.",
                 ide->path);

        return 1;
    }
    if (path[0] != '\0') {
        if (strlen(path) >= sizeof chosen) {
            snprintf(message, size, "The socket path is too long.");

            return 1;
        }
        snprintf(chosen, sizeof chosen, "%s", path);
    } else if (ide_default_path(chosen, sizeof chosen) != 0) {
        snprintf(message, size, "The socket path is too long.");

        return 1;
    }
    if (chosen[0] != '/') {
        snprintf(message, size, "The socket path must be absolute: %s.",
                 chosen);

        return 1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(message, size, "socket: %s.", strerror(errno));

        return 1;
    }
    old_mask = umask(0177);
    result = unix_call(fd, chosen, 0);
    saved = errno;
    if (result != 0 && saved == EADDRINUSE) {
        int probe = ide_connect(chosen);

        if (probe < 0 && errno == ECONNREFUSED) {
            unlink(chosen);
            result = unix_call(fd, chosen, 0);
            saved = errno;
        } else if (probe >= 0) {
            close(probe);
        }
    }
    umask(old_mask);
    if (result != 0) {
        close(fd);
        snprintf(message, size, "%s: %s.", chosen, strerror(saved));

        return 1;
    }
    if (chmod(chosen, 0600) != 0 || listen(fd, 8) != 0 ||
        make_nonblocking(fd) != 0) {
        snprintf(message, size, "%s: cannot start the server (%s).", chosen,
                 strerror(errno));
        close(fd);
        unlink(chosen);

        return 1;
    }
    ide->listen_fd = fd;
    snprintf(ide->path, sizeof ide->path, "%s", chosen);
    if (sync_records(ide, 0) != 0) {
        teardown(ide);
        snprintf(message, size, "%s: cannot follow every buffer.", chosen);

        return 1;
    }
    snprintf(message, size, "Control server on %s.", chosen);

    return 0;
}


/* ---- The commands ---- */

typedef int (*command_fn)(struct ide *ide, const struct request *request,
                          struct sb *out, char *error, size_t size);

/* The command of the client which asks: the table gives it to us. */
static struct ide_client *current_client;

/* A buffer which a request names. */
struct target {
    struct bufent *entry;
    struct buffer *buffer;
    struct ide_buffer *record;
};


static struct bufent *
entry_by_number(const struct ide *ide, long long id)
{
    const struct bufferlist *list = &ide->editor->buffers;
    size_t i;

    if (id == 0) {
        return list->active;
    }
    for (i = 0; i < bufferlist_count(list); i++) {
        struct bufent *entry = bufferlist_at(list, i);

        if (entry->id == id) {
            return entry;
        }
    }

    return NULL;
}


/* Find the buffer with a number.  The number zero is the current buffer
 * (the rule for clients of the first protocol). */
static int
find_target(struct ide *ide, long long id, struct target *target,
            char *error, size_t size)
{
    struct bufent *entry = entry_by_number(ide, id);

    if (entry == NULL) {
        snprintf(error, size, "There is no buffer %lld.", id);

        return 1;
    }
    target->entry = entry;
    target->buffer = entry->buffer;
    target->record = find_record(ide, entry->id);
    if (target->record == NULL) {
        snprintf(error, size, "The buffer %d cannot be followed.", entry->id);

        return 1;
    }

    return 0;
}


/* The buffer of the request: the field "buffer", which may be left out
 * (the current buffer). */
static int
buffer_arg(struct ide *ide, const struct request *request,
           struct target *target, char *error, size_t size)
{
    long long id = 0;

    if (int_arg(request, "buffer", 0, 0, &id, error, size) != 0) {
        return 1;
    }

    return find_target(ide, id, target, error, size);
}


static int
position_valid(const struct buffer *buffer, size_t line, size_t offset)
{
    size_t count = buffer_line_count(buffer);
    size_t length = 0;

    if (line < count) {
        buffer_line_text(buffer, line, &length);

        return offset <= length;
    }
    if (line == count) {
        if (offset != 0) {
            return 0;
        }

        return count == 0 || buffer_line_end(buffer, count - 1) !=
            LINE_END_NONE;
    }

    return 0;
}


/* The view which holds the cursor of a buffer: the live view for the current
 * buffer, else the view of a window which shows it, else the place where the
 * cursor was last. */
static struct view *
target_view(struct ide *ide, struct bufent *entry)
{
    struct windows *windows = &ide->editor->windows;
    size_t i;

    if (entry == ide->editor->buffers.active) {
        return &ide->editor->view;
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry) {
            return windows_view(windows, window);
        }
    }

    return &entry->last;
}


/* Bring the cursors of a buffer back into its text after an edit. */
static void
validate_views(struct ide *ide, struct bufent *entry)
{
    struct windows *windows = &ide->editor->windows;
    size_t i;

    view_validate(&entry->last);
    if (entry == ide->editor->buffers.active) {
        view_validate(&ide->editor->view);
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry && window != windows->current) {
            view_validate(windows_view(windows, window));
        }
    }
}


static int
cmd_hello(struct ide *ide, const struct request *request, struct sb *out,
          char *error, size_t size)
{
    LMSB_UNUSED(ide);
    LMSB_UNUSED(request);
    LMSB_UNUSED(error);
    LMSB_UNUSED(size);
    sb_string_field(out, "program", "lmsb");
    sb_number_field(out, "protocol", PROTOCOL_VERSION);
    sb_number_field(out, "pid", conv_ull(getpid()));

    return 0;
}


static int
cmd_ping(struct ide *ide, const struct request *request, struct sb *out,
         char *error, size_t size)
{
    struct target target;

    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    sb_number_field(out, "version", target.record->version);

    return 0;
}


static int
cmd_buffers(struct ide *ide, const struct request *request, struct sb *out,
            char *error, size_t size)
{
    struct bufferlist *list = &ide->editor->buffers;
    size_t i;

    LMSB_UNUSED(request);
    LMSB_UNUSED(error);
    LMSB_UNUSED(size);
    sb_puts(out, ",\"buffers\":[");
    for (i = 0; i < bufferlist_count(list); i++) {
        struct bufent *entry = bufferlist_at(list, i);
        struct file *file = bufferlist_file(list, entry);
        struct ide_buffer *record = find_record(ide, entry->id);

        if (i > 0) {
            sb_puts(out, ",");
        }
        sb_printf(out, "{\"id\":%d", entry->id);
        sb_string_field(out, "name", entry->name);
        sb_string_field(out, "path", file->path != NULL ? file->path : "");
        sb_number_field(out, "lines", buffer_line_count(entry->buffer));
        sb_number_field(out, "bytes", buffer_size(entry->buffer));
        sb_bool_field(out, "modified", buffer_modified(entry->buffer));
        sb_number_field(out, "version", record != NULL ? record->version : 0);
        sb_bool_field(out, "current", entry == list->active);
        sb_bool_field(out, "scratch", entry->scratch);
        sb_puts(out, "}");
    }
    sb_puts(out, "]");

    return 0;
}


/* Put the text of a range into "raw", with the ends of the lines.  Returns
 * nonzero if it is too large. */
static int
collect_range(const struct buffer *buffer, size_t line, size_t offset,
              size_t end_line, size_t end_offset, struct sb *raw)
{
    size_t count = buffer_line_count(buffer);
    size_t l;

    for (l = line; l <= end_line && l < count; l++) {
        size_t length = 0;
        const char *text = buffer_line_text(buffer, l, &length);
        size_t from = l == line ? offset : 0;
        size_t to = l == end_line ? end_offset : length;

        if (to > from) {
            sb_add(raw, text + from, to - from);
        }
        if (l < end_line) {
            switch (buffer_line_end(buffer, l)) {
            case LINE_END_LF:
                sb_puts(raw, "\n");
                break;
            case LINE_END_CRLF:
                sb_puts(raw, "\r\n");
                break;
            case LINE_END_CR:
                sb_puts(raw, "\r");
                break;
            case LINE_END_NONE:
            default:
                break;
            }
        }
        if (raw->length > IDE_TEXT_MAX) {
            return 1;
        }
    }

    return raw->failed;
}


static int
cmd_read(struct ide *ide, const struct request *request, struct sb *out,
         char *error, size_t size)
{
    struct target target;
    size_t line = 0;
    size_t offset = 0;
    size_t end_line;
    size_t end_offset;
    struct sb raw;

    memset(&raw, 0, sizeof raw);
    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    buffer_end_position(target.buffer, &end_line, &end_offset);
    if (find_field(request, "line") != NULL &&
        position_arg(request, "line", "offset", &line, &offset, error,
                     size) != 0) {
        return 1;
    }
    if (find_field(request, "end_line") != NULL &&
        position_arg(request, "end_line", "end_offset", &end_line,
                     &end_offset, error, size) != 0) {
        return 1;
    }
    if (position_valid(target.buffer, line, offset) == 0 ||
        position_valid(target.buffer, end_line, end_offset) == 0 ||
        end_line < line || (end_line == line && end_offset < offset)) {
        snprintf(error, size, "The range is not valid.");

        return 1;
    }
    if (collect_range(target.buffer, line, offset, end_line, end_offset,
                      &raw) != 0) {
        sb_free(&raw);
        snprintf(error, size, "The range is too large (more than %d bytes); "
                 "read it in pieces.", IDE_TEXT_MAX);

        return 1;
    }
    sb_puts(out, ",\"text\":\"");
    sb_json(out, raw.data != NULL ? raw.data : "", raw.length);
    sb_puts(out, "\"");
    sb_number_field(out, "version", target.record->version);
    sb_free(&raw);

    return 0;
}


/* The three edits: insert, delete and replace. */
static int
edit(struct ide *ide, const struct request *request, struct sb *out,
     char *error, size_t size, int has_end, int has_text)
{
    struct target target;
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    const char *text = "";
    size_t length = 0;
    int result;

    if (buffer_arg(ide, request, &target, error, size) != 0 ||
        position_arg(request, "line", "offset", &line, &offset, error,
                     size) != 0) {
        return 1;
    }
    end_line = line;
    end_offset = offset;
    if (has_end != 0 &&
        position_arg(request, "end_line", "end_offset", &end_line,
                     &end_offset, error, size) != 0) {
        return 1;
    }
    if (has_text != 0 &&
        string_arg(request, "text", 1, &text, &length, error, size) != 0) {
        return 1;
    }
    target.record->last_end_line = line;
    target.record->last_end_offset = offset;
    result = buffer_replace(target.buffer, line, offset, end_line,
                            end_offset, text, length);
    if (result == BUFFER_READ_ONLY) {
        snprintf(error, size, "Buffer is read only.");

        return 1;
    }
    if (result > 0) {
        snprintf(error, size, "A position is not valid.");

        return 1;
    }
    if (result < 0) {
        snprintf(error, size, "Out of memory.");

        return 1;
    }
    validate_views(ide, target.entry);
    sb_number_field(out, "end_line", target.record->last_end_line);
    sb_number_field(out, "end_offset", target.record->last_end_offset);
    sb_number_field(out, "version", target.record->version);

    return 0;
}


static int
cmd_insert(struct ide *ide, const struct request *request, struct sb *out,
           char *error, size_t size)
{
    return edit(ide, request, out, error, size, 0, 1);
}


static int
cmd_delete(struct ide *ide, const struct request *request, struct sb *out,
           char *error, size_t size)
{
    return edit(ide, request, out, error, size, 1, 0);
}


static int
cmd_replace(struct ide *ide, const struct request *request, struct sb *out,
            char *error, size_t size)
{
    return edit(ide, request, out, error, size, 1, 1);
}


static int
cmd_get_cursor(struct ide *ide, const struct request *request,
               struct sb *out, char *error, size_t size)
{
    struct target target;
    struct view *view;
    struct column_info info;

    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    view = target_view(ide, target.entry);
    view_validate(view);
    memset(&info, 0, sizeof info);
    buffer_find_column(target.buffer, view->line, view->column, &info);
    sb_number_field(out, "line", view->line);
    sb_number_field(out, "offset", info.offset);
    sb_number_field(out, "column", view->column);

    return 0;
}


static int
cmd_set_cursor(struct ide *ide, const struct request *request,
               struct sb *out, char *error, size_t size)
{
    struct target target;
    struct view *view;
    size_t line;
    size_t offset;
    size_t column = 0;

    if (buffer_arg(ide, request, &target, error, size) != 0 ||
        position_arg(request, "line", "offset", &line, &offset, error,
                     size) != 0) {
        return 1;
    }
    if (position_valid(target.buffer, line, offset) == 0) {
        snprintf(error, size, "The position is not valid.");

        return 1;
    }
    if (line < buffer_line_count(target.buffer)) {
        column = buffer_column_of_offset(target.buffer, line, offset);
    }
    view = target_view(ide, target.entry);
    view_goto(view, line, column);
    sb_number_field(out, "line", view->line);
    sb_number_field(out, "column", view->column);

    return 0;
}


static int
cmd_get_mark(struct ide *ide, const struct request *request, struct sb *out,
             char *error, size_t size)
{
    struct target target;
    struct marks *marks;
    size_t line = 0;
    size_t column = 0;

    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    marks = bufferlist_marks(&ide->editor->buffers, target.entry);
    sb_number_field(out, "kind", marks_kind(marks));
    if (marks_anchor(marks, &line, &column) == 0) {
        sb_number_field(out, "line", line);
        sb_number_field(out, "column", column);
    }

    return 0;
}


static int
cmd_set_mark(struct ide *ide, const struct request *request, struct sb *out,
             char *error, size_t size)
{
    struct target target;
    struct marks *marks;
    long long kind = 0;
    size_t line;
    size_t offset;
    size_t column = 0;

    LMSB_UNUSED(out);
    if (buffer_arg(ide, request, &target, error, size) != 0 ||
        int_arg(request, "kind", 1, 0, &kind, error, size) != 0 ||
        position_arg(request, "line", "offset", &line, &offset, error,
                     size) != 0) {
        return 1;
    }
    if (kind < 1 || kind > 4 || marks_kind_valid(conv_int(kind)) == 0 ||
        position_valid(target.buffer, line, offset) == 0) {
        snprintf(error, size, "The kind is 1 (inclusive), 2 (column), 3 "
                 "(line) or 4 (non-inclusive), and the position must be "
                 "valid.");

        return 1;
    }
    if (line < buffer_line_count(target.buffer)) {
        column = buffer_column_of_offset(target.buffer, line, offset);
    }
    marks = bufferlist_marks(&ide->editor->buffers, target.entry);
    if (marks_drop(marks, marks_kind_of(conv_int(kind)), line, column) != 0) {
        snprintf(error, size, "The mark could not be set.");

        return 1;
    }

    return 0;
}


static int
cmd_clear_mark(struct ide *ide, const struct request *request,
               struct sb *out, char *error, size_t size)
{
    struct target target;

    LMSB_UNUSED(out);
    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    marks_raise(bufferlist_marks(&ide->editor->buffers, target.entry));

    return 0;
}


static int
cmd_command(struct ide *ide, const struct request *request, struct sb *out,
            char *error, size_t size)
{
    struct editor *editor = ide->editor;
    struct ide_buffer *record;
    const char *text;
    size_t length;
    int status;

    if (string_arg(request, "command", 1, &text, &length, error, size) != 0) {
        return 1;
    }
    if (length == 0 || strlen(text) != length) {
        snprintf(error, size, "The command is empty or has a NUL byte.");

        return 1;
    }
    editor->message[0] = '\0';
    editor->message_is_error = 0;
    status = editor_command(editor, text);
    sync_records(ide, 1);
    record = find_record(ide, editor->buffers.active->id);
    sb_number_field(out, "status", conv_ull(status));
    sb_string_field(out, "message", editor->message);
    sb_bool_field(out, "is_error", editor->message_is_error);
    sb_number_field(out, "version", record != NULL ? record->version : 0);
    sb_number_field(out, "buffer", conv_ull(editor->buffers.active->id));

    return 0;
}


static int
cmd_open(struct ide *ide, const struct request *request, struct sb *out,
         char *error, size_t size)
{
    struct editor *editor = ide->editor;
    const char *path;
    size_t length;
    char text[PATH_MAX + 256];
    enum files_status status;
    int force;

    if (string_arg(request, "path", 1, &path, &length, error, size) != 0 ||
        bool_arg(request, "force", &force, error, size) != 0) {
        return 1;
    }
    if (length == 0 || strlen(path) != length) {
        snprintf(error, size, "The path is empty or has a NUL byte.");

        return 1;
    }
    if (force == 0 && buffer_modified(editor->buffer) != 0) {
        snprintf(error, size, "The buffer has changes which are not saved; "
                 "save first or give \"force\":true.");

        return 1;
    }
    status = editor_open(editor, path, text, sizeof text);
    if (status == FILES_ERROR) {
        snprintf(error, size, "%s", text);

        return 1;
    }
    sb_string_field(out, "status", status == FILES_NEW ? "new" :
                    status == FILES_PENDING ? "pending" : "ok");
    sb_string_field(out, "message", text);
    sb_number_field(out, "buffer", conv_ull(editor->buffers.active->id));

    return 0;
}


static int
cmd_open_buffer(struct ide *ide, const struct request *request,
                struct sb *out, char *error, size_t size)
{
    struct editor *editor = ide->editor;
    const char *path;
    size_t length;
    char text[PATH_MAX + 256];
    struct bufent *entry = NULL;
    enum files_status status;
    int existing = 0;
    int show;

    if (string_arg(request, "path", 1, &path, &length, error, size) != 0 ||
        bool_arg(request, "show", &show, error, size) != 0) {
        return 1;
    }
    if (length == 0 || strlen(path) != length) {
        snprintf(error, size, "The path is empty or has a NUL byte.");

        return 1;
    }
    status = filebuf_open(&editor->buffers, &editor->windows,
                          &editor->macros, path, show, &entry, &existing,
                          text, sizeof text);
    if (status == FILES_ERROR) {
        snprintf(error, size, "%s", text);

        return 1;
    }
    sync_records(ide, 1);
    sb_number_field(out, "buffer", conv_ull(entry->id));
    sb_string_field(out, "status", existing != 0 ? "existing" :
                    status == FILES_NEW ? "new" :
                    status == FILES_PENDING ? "pending" : "ok");
    sb_string_field(out, "message", text);

    return 0;
}


/* The window of the field "window", or the current window. */
static int
window_arg(struct ide *ide, const struct request *request,
           struct window **window, char *error, size_t size)
{
    struct windows *windows = &ide->editor->windows;
    long long id = 0;
    size_t i;

    if (int_arg(request, "window", 0, 0, &id, error, size) != 0) {
        return 1;
    }
    if (id == 0) {
        *window = windows->current;

        return 0;
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *candidate = windows_at(windows, i);

        if (candidate->id == id) {
            *window = candidate;

            return 0;
        }
    }
    snprintf(error, size, "There is no window %lld.", id);

    return 1;
}


static int
cmd_switch_buffer(struct ide *ide, const struct request *request,
                  struct sb *out, char *error, size_t size)
{
    struct editor *editor = ide->editor;
    struct target target;
    struct window *window;
    long long id = 0;

    if (int_arg(request, "buffer", 1, 0, &id, error, size) != 0 ||
        window_arg(ide, request, &window, error, size) != 0) {
        return 1;
    }
    if (id == 0 || find_target(ide, id, &target, error, size) != 0) {
        if (id == 0) {
            snprintf(error, size, "There is no buffer 0 to switch to.");
        }

        return 1;
    }
    windows_attach(&editor->windows, window, target.entry);
    sb_number_field(out, "buffer", conv_ull(target.entry->id));
    sb_number_field(out, "window", conv_ull(window->id));

    return 0;
}


static int
cmd_close_buffer(struct ide *ide, const struct request *request,
                 struct sb *out, char *error, size_t size)
{
    struct editor *editor = ide->editor;
    struct target target;
    struct bufent *now;
    long long id = 0;
    int force;

    if (int_arg(request, "buffer", 1, 0, &id, error, size) != 0 ||
        bool_arg(request, "force", &force, error, size) != 0) {
        return 1;
    }
    if (id == 0) {
        snprintf(error, size, "Name the buffer to close by its number.");

        return 1;
    }
    if (find_target(ide, id, &target, error, size) != 0) {
        return 1;
    }
    if (force == 0 && target.entry->scratch == 0 &&
        bufferlist_modified(&editor->buffers, target.entry) != 0) {
        snprintf(error, size, "The buffer has changes which are not saved; "
                 "save first or give \"force\":true.");

        return 1;
    }
    now = windows_delete_buffer(&editor->windows, target.entry);
    if (now == NULL) {
        snprintf(error, size, "Out of memory.");

        return 1;
    }
    sync_records(ide, 1);
    sb_number_field(out, "current", conv_ull(now->id));

    return 0;
}


static int
cmd_save(struct ide *ide, const struct request *request, struct sb *out,
         char *error, size_t size)
{
    struct editor *editor = ide->editor;
    struct bufent *entry;
    struct file *file;
    char text[PATH_MAX + 256];
    enum files_status status;
    long long id = 0;
    int force;

    if (bool_arg(request, "force", &force, error, size) != 0 ||
        int_arg(request, "buffer", 0, 0, &id, error, size) != 0) {
        return 1;
    }
    entry = entry_by_number(ide, id);
    if (entry == NULL) {
        snprintf(error, size, "There is no buffer %lld.", id);

        return 1;
    }
    file = bufferlist_file(&editor->buffers, entry);
    macro_lang_before_save(&editor->macros, file);
    status = file_save(file, force, text, sizeof text);
    if (status == FILES_ERROR || status == FILES_NO_PATH) {
        snprintf(error, size, "%s", text);

        return 1;
    }
    if (status == FILES_OK) {
        if (entry == editor->buffers.active) {
            macro_marks_saved(&editor->marks);
        } else {
            undo_sync(bufferlist_undo(&editor->buffers, entry));
        }
        snprintf(text, sizeof text, "Wrote %zu bytes to %s.",
                 buffer_size(entry->buffer), file->path);
    }
    sb_string_field(out, "status", status == FILES_OK ? "ok" :
                    status == FILES_CHANGED ? "changed" : "pending");
    sb_string_field(out, "message", text);

    return 0;
}


static int
cmd_windows(struct ide *ide, const struct request *request, struct sb *out,
            char *error, size_t size)
{
    struct windows *windows = &ide->editor->windows;
    size_t i;

    LMSB_UNUSED(request);
    LMSB_UNUSED(error);
    LMSB_UNUSED(size);
    sb_puts(out, ",\"windows\":[");
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);
        struct view *view = windows_view(windows, window);
        int x;
        int y;
        int width;
        int height;

        windows_text_rect(windows, window, &x, &y, &width, &height);
        if (i > 0) {
            sb_puts(out, ",");
        }
        sb_printf(out, "{\"id\":%d,\"buffer\":%d", window->id,
                  window->entry->id);
        sb_number_field(out, "line", view->line);
        sb_number_field(out, "column", view->column);
        sb_number_field(out, "top", view->top);
        sb_number_field(out, "left", view->left);
        sb_number_field(out, "width", view->width);
        sb_number_field(out, "height", view->height);
        sb_printf(out, ",\"x\":%d,\"y\":%d,\"cols\":%d,\"rows\":%d", window->x,
                  window->y, window->width, window->height);
        sb_bool_field(out, "current", window == windows->current);
        sb_puts(out, "}");
    }
    sb_puts(out, "]");

    return 0;
}


static int
cmd_split_window(struct ide *ide, const struct request *request,
                 struct sb *out, char *error, size_t size)
{
    struct windows *windows = &ide->editor->windows;
    struct window *window;
    struct window *fresh;
    const struct jfield *how = find_field(request, "how");
    enum window_orientation orientation = WINDOW_SIDE_BY_SIDE;

    if (window_arg(ide, request, &window, error, size) != 0) {
        return 1;
    }
    if (how != NULL && how->type == J_STRING &&
        strcmp(how->text, "stacked") == 0) {
        orientation = WINDOW_STACKED;
    } else if (how != NULL && (how->type != J_STRING ||
                               strcmp(how->text, "side") != 0)) {
        snprintf(error, size, "The field \"how\" is \"side\" or \"stacked\".");

        return 1;
    }
    fresh = windows_split(windows, window, orientation);
    if (fresh == NULL) {
        snprintf(error, size, "The window cannot be split (too small, or "
                 "out of memory).");

        return 1;
    }
    sb_number_field(out, "window", conv_ull(fresh->id));

    return 0;
}


static int
cmd_close_window(struct ide *ide, const struct request *request,
                 struct sb *out, char *error, size_t size)
{
    struct windows *windows = &ide->editor->windows;
    struct window *window;
    struct window *taken;

    if (window_arg(ide, request, &window, error, size) != 0) {
        return 1;
    }
    taken = windows_close(windows, window);
    if (taken == NULL) {
        snprintf(error, size, "The only window cannot be closed.");

        return 1;
    }
    sb_number_field(out, "window", conv_ull(taken->id));
    sb_number_field(out, "current", conv_ull(windows->current->id));

    return 0;
}


static int
cmd_focus_window(struct ide *ide, const struct request *request,
                 struct sb *out, char *error, size_t size)
{
    struct windows *windows = &ide->editor->windows;
    struct window *window;

    if (window_arg(ide, request, &window, error, size) != 0) {
        return 1;
    }
    windows_focus(windows, window);
    sb_number_field(out, "window", conv_ull(window->id));
    sb_number_field(out, "buffer", conv_ull(window->entry->id));

    return 0;
}


static int
cmd_subscribe(struct ide *ide, const struct request *request,
              struct sb *out, char *error, size_t size)
{
    struct target target;
    int all;

    if (bool_arg(request, "all", &all, error, size) != 0) {
        return 1;
    }
    if (all != 0) {
        current_client->subscribed_all = 1;
        sb_number_field(out, "buffers", bufferlist_count(
                            &ide->editor->buffers));

        return 0;
    }
    if (buffer_arg(ide, request, &target, error, size) != 0) {
        return 1;
    }
    if (client_listen(current_client, target.entry->id) != 0) {
        snprintf(error, size, "Too many subscriptions.");

        return 1;
    }
    sb_number_field(out, "buffer", conv_ull(target.entry->id));
    sb_number_field(out, "version", target.record->version);

    return 0;
}


static int
cmd_unsubscribe(struct ide *ide, const struct request *request,
                struct sb *out, char *error, size_t size)
{
    struct target target;
    long long id = 0;
    int all;

    if (bool_arg(request, "all", &all, error, size) != 0 ||
        int_arg(request, "buffer", 0, -1, &id, error, size) != 0) {
        return 1;
    }
    if (all != 0 || id < 0) {
        current_client->subscribed_all = 0;
        current_client->subscribed_count = 0;
        sb_number_field(out, "buffers", 0);

        return 0;
    }
    if (find_target(ide, id, &target, error, size) != 0) {
        return 1;
    }
    client_forget(current_client, target.entry->id);
    sb_number_field(out, "buffer", conv_ull(target.entry->id));
    sb_number_field(out, "version", target.record->version);

    return 0;
}


static const struct {
    const char *name;
    command_fn function;
} commands[] = {
    { "hello", cmd_hello },
    { "ping", cmd_ping },
    { "buffers", cmd_buffers },
    { "read", cmd_read },
    { "insert", cmd_insert },
    { "delete", cmd_delete },
    { "replace", cmd_replace },
    { "get_cursor", cmd_get_cursor },
    { "set_cursor", cmd_set_cursor },
    { "get_mark", cmd_get_mark },
    { "set_mark", cmd_set_mark },
    { "clear_mark", cmd_clear_mark },
    { "command", cmd_command },
    { "open", cmd_open },
    { "open_buffer", cmd_open_buffer },
    { "switch_buffer", cmd_switch_buffer },
    { "close_buffer", cmd_close_buffer },
    { "save", cmd_save },
    { "windows", cmd_windows },
    { "split_window", cmd_split_window },
    { "close_window", cmd_close_window },
    { "focus_window", cmd_focus_window },
    { "subscribe", cmd_subscribe },
    { "unsubscribe", cmd_unsubscribe }
};


static void
answer_error(struct ide_client *client, const char *id, const char *reason)
{
    struct sb sb;

    memset(&sb, 0, sizeof sb);
    sb_puts(&sb, "{");
    if (id[0] != '\0') {
        sb_printf(&sb, "\"id\":%s,", id);
    }
    sb_puts(&sb, "\"ok\":false,\"error\":\"");
    sb_json(&sb, reason, strlen(reason));
    sb_puts(&sb, "\"}\n");
    if (sb.failed == 0) {
        client_queue(client, sb.data, sb.length);
    } else {
        client->dead = 1;
    }
    sb_free(&sb);
}


/* Run one request line and queue the answer. */
static void
handle_line(struct ide *ide, struct ide_client *client, const char *line,
            size_t length)
{
    struct request request;
    const char *reason = "";
    const struct jfield *name;
    char id[ID_MAX];
    char error[PATH_MAX + 256];
    struct sb out;
    size_t i;
    int failed = 1;

    if (parse_request(line, length, &request, &reason) != 0) {
        char text[200];

        request_free(&request);
        snprintf(text, sizeof text, "Bad request: %s.", reason);
        answer_error(client, "", text);

        return;
    }
    if (make_id(&request, id, sizeof id) != 0) {
        request_free(&request);
        answer_error(client, "", "The id must be an integer or a short "
                     "string.");

        return;
    }
    name = find_field(&request, "cmd");
    if (name == NULL || name->type != J_STRING) {
        request_free(&request);
        answer_error(client, id, "The field \"cmd\" (a string) is needed.");

        return;
    }
    ide_sync(ide);
    memset(&out, 0, sizeof out);
    sb_puts(&out, "{");
    if (id[0] != '\0') {
        sb_printf(&out, "\"id\":%s,", id);
    }
    sb_puts(&out, "\"ok\":true");
    snprintf(error, sizeof error, "Unknown command \"%.40s\".", name->text);
    for (i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        if (strcmp(commands[i].name, name->text) == 0) {
            ide->handling = 1;
            current_client = client;
            failed = commands[i].function(ide, &request, &out, error,
                                          sizeof error);
            current_client = NULL;
            ide->handling = 0;
            break;
        }
    }
    if (failed == 0 && out.failed == 0) {
        sb_puts(&out, "}\n");
        client_queue(client, out.data, out.length);
    } else if (failed == 0) {
        answer_error(client, id, "Out of memory.");
    } else {
        answer_error(client, id, error);
    }
    sb_free(&out);
    request_free(&request);
}


/* ---- The loop ---- */

/* Take the complete lines out of the input of a client and run them. */
static void
run_lines(struct ide *ide, struct ide_client *client)
{
    size_t start = 0;

    while (client->dead == 0 && ide->listen_fd >= 0) {
        char *newline = memchr(client->in + start, '\n',
                               client->in_length - start);
        size_t length;

        if (newline == NULL) {
            break;
        }
        length = conv_size(newline - (client->in + start));
        if (length > 0) {
            handle_line(ide, client, client->in + start, length);
        }
        start += length + 1;
        if (ide->stop_requested != 0) {
            client_flush(client);
            teardown(ide);

            return;
        }
    }
    if (start > 0 && client->in != NULL) {
        memmove(client->in, client->in + start, client->in_length - start);
        client->in_length -= start;
    }
    if (client->dead == 0 && client->in_length > IDE_LINE_MAX) {
        answer_error(client, "", "The request line is too long.");
        client_flush(client);
        client->dead = 1;
    }
}


static void
client_read(struct ide *ide, struct ide_client *client)
{
    size_t total = 0;

    while (client->dead == 0 && ide->listen_fd >= 0 && total < READ_PER_POLL) {
        char chunk[READ_CHUNK];
        ssize_t n = recv(client->fd, chunk, sizeof chunk, 0);

        if (n > 0) {
            if (client->in_length + conv_size(n) > client->in_capacity) {
                size_t wanted = client->in_capacity != 0 ?
                    client->in_capacity : 4096;
                char *grown;

                while (wanted < client->in_length + conv_size(n)) {
                    wanted *= 2;
                }
                grown = realloc(client->in, wanted);
                if (grown == NULL) {
                    client->dead = 1;
                    break;
                }
                client->in = grown;
                client->in_capacity = wanted;
            }
            memcpy(client->in + client->in_length, chunk, conv_size(n));
            client->in_length += conv_size(n);
            total += conv_size(n);
            run_lines(ide, client);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && oserr_would_block(errno) != 0) {
            break;
        } else {
            client->dead = 1;
        }
    }
}


static void
accept_clients(struct ide *ide)
{
    while (1) {
        int fd = accept(ide->listen_fd, NULL, NULL);
        size_t i;

        if (fd < 0) {
            return;
        }
        if (make_nonblocking(fd) != 0) {
            close(fd);
            continue;
        }
        for (i = 0; i < IDE_CLIENTS; i++) {
            if (ide->client[i].fd < 0) {
                memset(&ide->client[i], 0, sizeof ide->client[i]);
                ide->client[i].fd = fd;
                break;
            }
        }
        if (i == IDE_CLIENTS) {
            close(fd);
        }
    }
}


void
ide_poll(struct ide *ide)
{
    struct pollfd fds[IDE_CLIENTS + 1];
    size_t owner[IDE_CLIENTS + 1];
    size_t count = 0;
    size_t i;

    if (ide->listen_fd < 0) {
        return;
    }
    ide_sync(ide);
    fds[0].fd = ide->listen_fd;
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    count = 1;
    for (i = 0; i < IDE_CLIENTS; i++) {
        if (ide->client[i].fd >= 0) {
            fds[count].fd = ide->client[i].fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            owner[count] = i;
            count++;
        }
    }
    if (poll(fds, count, 0) > 0) {
        if ((fds[0].revents & POLLIN) != 0) {
            accept_clients(ide);
        }
        for (i = 1; i < count && ide->listen_fd >= 0; i++) {
            struct ide_client *client = &ide->client[owner[i]];

            if ((fds[i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
                client_read(ide, client);
            }
        }
    }
    if (ide->listen_fd < 0) {
        return;
    }
    for (i = 0; i < IDE_CLIENTS; i++) {
        struct ide_client *client = &ide->client[i];

        if (client->fd >= 0) {
            client_flush(client);
            if (client->dead != 0) {
                client_close(client);
            }
        }
    }
}
