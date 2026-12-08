/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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

#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "statedir.h"

#include "config.h"
#include "oserr.h"
#include "conv.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define RECORD_VERSION 1
#define LINE_LIMIT 4200
#define SECONDS_PER_DAY 86400LL


/* ---- Small helpers ---- */

static int
join(char *out, size_t size, const char *first, const char *second)
{
    int length = snprintf(out, size, "%s%s", first, second);

    return length < 0 || conv_size(length) >= size;
}


static void
say(char *message, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

static void
say(char *message, size_t size, const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(message, size, format, arguments);
    va_end(arguments);
}


static void
tell(const struct statedir *sd, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

static void
tell(const struct statedir *sd, const char *format, ...)
{
    char text[PATH_MAX + 300];
    va_list arguments;

    if (sd->report == NULL) {
        return;
    }
    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    sd->report(sd->report_context, text);
}


/* Run the atomic write with a mask which makes files 0600 and directories
 * 0700. */
static int
write_private(const char *path, const char *bytes, size_t length,
              char *message, size_t size)
{
    mode_t old = umask(077);
    int result = config_write_atomic(path, bytes, length, message, size);

    umask(old);

    return result;
}


static int
make_private(const char *directory, char *message, size_t size)
{
    mode_t old = umask(077);
    int number = config_make_path(directory);

    umask(old);
    if (number != 0) {
        say(message, size, "%s: %s", directory, strerror(number));

        return 1;
    }

    return 0;
}


/* ---- The place ---- */

unsigned long long
statedir_hash(const char *text)
{
    unsigned long long hash = 14695981039346656037ULL;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        hash ^= conv_uchar(text[i]);
        hash *= 1099511628211ULL;
    }

    return hash;
}


void
statedir_init(struct statedir *sd)
{
    memset(sd, 0, sizeof *sd);
    sd->hash = statedir_hash;
    sd->history_lines = STATEDIR_HISTORY_LINES;
}


int
statedir_locate(struct statedir *sd, const char *override, const char *home,
                const char *fallback)
{
    sd->root[0] = '\0';
    sd->note[0] = '\0';
    if (override != NULL && override[0] != '\0') {
        return join(sd->root, sizeof sd->root, override, "");
    }
    if (home != NULL && home[0] != '\0') {
        char base[PATH_MAX];

        if (join(base, sizeof base, home, "") != 0) {
            return 1;
        }
        while (strlen(base) > 1 && base[strlen(base) - 1] == '/') {
            base[strlen(base) - 1] = '\0';
        }

        return join(sd->root, sizeof sd->root,
                    strcmp(base, "/") == 0 ? "" : base, "/.lms-b");
    }
    if (fallback != NULL && fallback[0] != '\0') {
        if (join(sd->root, sizeof sd->root, fallback, "/state") != 0) {
            return 1;
        }
        snprintf(sd->note, sizeof sd->note, "HOME is not set and "
                 "LMSB_STATE_DIR is not set; the state is kept in %s.",
                 sd->root);

        return 0;
    }

    return 1;
}


int
statedir_make(const struct statedir *sd, char *message, size_t size)
{
    char path[PATH_MAX];

    message[0] = '\0';
    if (sd->root[0] == '\0') {
        say(message, size, "There is no state directory.");

        return 1;
    }
    if (make_private(sd->root, message, size) != 0) {
        return 1;
    }
    if (join(path, sizeof path, sd->root, "/files") != 0 ||
        make_private(path, message, size) != 0) {
        return 1;
    }
    if (join(path, sizeof path, sd->root, "/projects") != 0 ||
        make_private(path, message, size) != 0) {
        return 1;
    }

    return 0;
}


void
statedir_canonical(const char *path, char *out, size_t size)
{
    char resolved[PATH_MAX];
    char parent[PATH_MAX];
    const char *slash;

    if (realpath(path, resolved) != NULL) {
        join(out, size, resolved, "");

        return;
    }
    slash = strrchr(path, '/');
    if (slash != NULL && slash != path &&
        conv_size(slash - path) < sizeof parent) {
        memcpy(parent, path, conv_size(slash - path));
        parent[slash - path] = '\0';
        if (realpath(parent, resolved) != NULL) {
            if (snprintf(out, size, "%s%s%s", resolved,
                         strcmp(resolved, "/") == 0 ? "" : "/",
                         slash + 1) < conv_uint_to_int(size)) {
                return;
            }
        }
    }
    join(out, size, path, "");
}


/* ---- Reading whole files and quoted values ---- */

static int
read_whole(struct statedir *sd, const char *path, char **bytes,
           size_t *length, char *message, size_t size)
{
    int result = config_read_file(path, bytes, length);

    if (result == 1) {
        return 1;
    }
    if (result != 0) {
        say(message, size, "%s: %s", path,
            errno != 0 ? strerror(errno) : "cannot be read");

        return 2;
    }
    sd->reads++;

    return 0;
}


/* Whether the bytes cannot be a state file at all: a zero byte, or text which
 * has something in it but no section header "[name]" in any line. */
static int
state_unusable(const char *bytes, size_t length)
{
    size_t at = 0;
    int content = 0;

    if (memchr(bytes, '\0', length) != NULL) {
        return 1;
    }
    while (at < length) {
        size_t end = at;

        while (end < length && bytes[end] != '\n') {
            end++;
        }
        if (bytes[at] == '[') {
            return 0;
        }
        if (end > at && bytes[at] != '#' && bytes[at] != ';' &&
            bytes[at] != '\r') {
            content = 1;
        }
        at = end + 1;
    }

    return content;
}


/* Move a file which cannot be used out of the way, to PATH.SUFFIX (then
 * PATH.SUFFIX.1 and so on), so that a good file can take its place and what
 * was there is not lost.  Returns nonzero if it could not be moved. */
static int
move_aside(const char *path, const char *suffix, char *name, size_t size)
{
    unsigned number;

    for (number = 0; number < 100; number++) {
        if (number == 0) {
            snprintf(name, size, "%s.%s", path, suffix);
        } else {
            snprintf(name, size, "%s.%s.%u", path, suffix, number);
        }
        if (access(name, F_OK) != 0) {
            return rename(path, name) != 0;
        }
    }

    return 1;
}


/* A state file which is not good or too new: move it aside and tell. */
static void
put_aside(const struct statedir *sd, const char *path, int newer)
{
    char name[PATH_MAX + 32];
    const char *why = newer != 0 ? "has a newer version than this lmsb "
        "understands" : "is not a state file";

    if (move_aside(path, newer != 0 ? "newer" : "bad", name,
                   sizeof name) != 0) {
        tell(sd, "state %s %s and cannot be moved aside; it is ignored.",
             path, why);

        return;
    }
    tell(sd, "state %s %s; moved to %s.", path, why, name);
}


static void
put_quoted(char *out, size_t size, const char *key, const char *value)
{
    size_t used = conv_size(snprintf(out, size, "%s=", key));

    if (used < size) {
        config_quote(value, strlen(value), 1, out + used, size - used);
    }
}


/* ---- The record of a file ---- */

void
statedir_record_init(struct statedir_record *record, const char *path)
{
    memset(record, 0, sizeof *record);
    snprintf(record->path, sizeof record->path, "%s", path);
    record->line = 1;
    record->column = 1;
    record->top_line = 1;
    record->top_column = 1;
}


void
statedir_record_stat(struct statedir_record *record)
{
    struct stat info;

    if (stat(record->path, &info) == 0 && S_ISREG(info.st_mode) != 0) {
        record->has_stat = 1;
        record->size = conv_ll(info.st_size);
        record->modified = conv_ll(info.st_mtime);
    } else {
        record->has_stat = 0;
    }
}


int
statedir_record_changed(const struct statedir_record *record)
{
    struct stat info;

    if (record->has_stat == 0) {
        return 0;
    }
    if (stat(record->path, &info) != 0) {
        return 1;
    }

    return conv_ll(info.st_size) != record->size ||
        conv_ll(info.st_mtime) != record->modified;
}


static void
add_text(char **text, size_t *length, size_t *capacity, const char *more)
{
    size_t extra = strlen(more);

    if (*text == NULL) {
        return;
    }
    if (*length + extra + 1 > *capacity) {
        size_t bigger = (*length + extra + 1) * 2;
        char *block = realloc(*text, bigger);

        if (block == NULL) {
            free(*text);
            *text = NULL;

            return;
        }
        *text = block;
        *capacity = bigger;
    }
    memcpy(*text + *length, more, extra + 1);
    *length += extra;
}


char *
statedir_record_text(const struct statedir_record *record, size_t *length)
{
    size_t capacity = 512;
    char *text = malloc(capacity);
    char line[PATH_MAX * 4 + 64];
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    text[0] = '\0';
    *length = 0;
    snprintf(line, sizeof line, "[record]\nversion=%d\n", RECORD_VERSION);
    add_text(&text, length, &capacity, line);
    put_quoted(line, sizeof line, "path", record->path);
    add_text(&text, length, &capacity, line);
    add_text(&text, length, &capacity, "\n");
    snprintf(line, sizeof line, "cursor=%lu,%lu\ntop=%lu,%lu\nused=%lld\n",
             record->line, record->column, record->top_line,
             record->top_column, record->used);
    add_text(&text, length, &capacity, line);
    if (record->has_stat != 0) {
        snprintf(line, sizeof line, "size=%lld\nmtime=%lld\n", record->size,
                 record->modified);
        add_text(&text, length, &capacity, line);
    }
    for (i = 0; i < record->mark_count; i++) {
        snprintf(line, sizeof line, "bookmark=%d at=%lu,%lu\n",
                 record->marks[i].number, record->marks[i].line,
                 record->marks[i].column);
        add_text(&text, length, &capacity, line);
    }
    add_text(&text, length, &capacity, record->extra);

    return text;
}


static int
parse_number(const char *text, unsigned long long limit,
             unsigned long long *value, const char **end)
{
    unsigned long long number = 0;
    size_t digits = 0;

    while (*text >= '0' && *text <= '9') {
        number = number * 10 + conv_ull(*text - '0');
        if (number > limit) {
            return 1;
        }
        text++;
        digits++;
    }
    if (digits == 0) {
        return 1;
    }
    *value = number;
    *end = text;

    return 0;
}


static int
parse_place(const char *text, unsigned long *line, unsigned long *column)
{
    unsigned long long first;
    unsigned long long second;
    const char *end;

    if (parse_number(text, 2000000000ULL, &first, &end) != 0 ||
        *end != ',' ||
        parse_number(end + 1, 2000000000ULL, &second, &end) != 0 ||
        *end != '\0' || first == 0 || second == 0) {
        return 1;
    }
    *line = first;
    *column = second;

    return 0;
}


/* Handle one line; returns nonzero if it is bad, and one if it is not
 * known (the caller keeps it). */
static int
handle_line(struct statedir_record *record, const char *line, int *has_path)
{
    const char *equal = strchr(line, '=');
    char key[32];
    const char *value;
    unsigned long long number;
    const char *end;

    if (equal == NULL || conv_size(equal - line) >= sizeof key ||
        equal == line) {
        return 2;
    }
    memcpy(key, line, conv_size(equal - line));
    key[equal - line] = '\0';
    value = equal + 1;
    if (strcmp(key, "version") == 0) {
        return parse_number(value, 1000000ULL, &number, &end) != 0 ||
            *end != '\0' ? 2 : 0;
    }
    if (strcmp(key, "path") == 0) {
        char *path = NULL;
        size_t length = 0;

        if (value[0] != '"' ||
            config_unquote(value, &path, &length, &end) != 0) {
            return 2;
        }
        if (*end != '\0' || length == 0 || strlen(path) != length ||
            length >= sizeof record->path || path[0] != '/') {
            free(path);

            return 2;
        }
        memcpy(record->path, path, length + 1);
        free(path);
        *has_path = 1;

        return 0;
    }
    if (strcmp(key, "cursor") == 0) {
        return parse_place(value, &record->line, &record->column) != 0 ?
            2 : 0;
    }
    if (strcmp(key, "top") == 0) {
        return parse_place(value, &record->top_line, &record->top_column) !=
            0 ? 2 : 0;
    }
    if (strcmp(key, "used") == 0) {
        if (parse_number(value, 99999999999ULL, &number, &end) != 0 ||
            *end != '\0') {
            return 2;
        }
        record->used = conv_i64(number);

        return 0;
    }
    if (strcmp(key, "size") == 0 || strcmp(key, "mtime") == 0) {
        if (parse_number(value, 99999999999999ULL, &number, &end) != 0 ||
            *end != '\0') {
            return 2;
        }
        record->has_stat = 1;
        if (strcmp(key, "size") == 0) {
            record->size = conv_i64(number);
        } else {
            record->modified = conv_i64(number);
        }

        return 0;
    }
    if (strcmp(key, "bookmark") == 0) {
        unsigned long long mark;
        unsigned long line_number;
        unsigned long column;

        if (parse_number(value, 99, &mark, &end) != 0 ||
            strncmp(end, " at=", 4) != 0 ||
            parse_place(end + 4, &line_number, &column) != 0 ||
            record->mark_count >= STATE_MAX_MARKS) {
            return 2;
        }
        record->marks[record->mark_count].number = conv_uint_to_int(mark);
        record->marks[record->mark_count].line = line_number;
        record->marks[record->mark_count].column = column;
        record->mark_count++;

        return 0;
    }

    return 1;
}


int
statedir_record_parse(struct statedir_record *record, const char *text,
                      size_t length, int *first)
{
    size_t start = 0;
    int number = 1;
    int has_path = 0;
    size_t extra = 0;
    char line[LINE_LIMIT];

    statedir_record_init(record, "");
    record->path[0] = '\0';
    *first = 0;
    while (start < length) {
        size_t end = start;
        size_t size;
        int result;

        while (end < length && text[end] != '\n') {
            end++;
        }
        size = end - start;
        if (size > 0 && text[end - 1] == '\r') {
            size--;
        }
        if (size >= sizeof line) {
            result = 2;
        } else {
            memcpy(line, text + start, size);
            line[size] = '\0';
            if (strlen(line) != size) {
                result = 2;
            } else if (size == 0 || line[0] == '#' || line[0] == '[') {
                result = 0;
            } else {
                result = handle_line(record, line, &has_path);
            }
            if (result == 1 && extra + size + 2 < sizeof record->extra) {
                memcpy(record->extra + extra, line, size);
                extra += size;
                record->extra[extra++] = '\n';
                record->extra[extra] = '\0';
            }
        }
        if (result == 2 && *first == 0) {
            *first = number;
        }
        number++;
        start = end < length ? end + 1 : end;
    }

    return has_path == 0;
}


/* The name of the file of a record in a slot. */
static int
record_file(const struct statedir *sd, const char *canonical, size_t slot,
            char *path, size_t size)
{
    unsigned long long hash = sd->hash(canonical);
    int length;

    if (slot == 0) {
        length = snprintf(path, size, "%s/files/%02x/%016llx", sd->root,
                          conv_uint(conv_i64(hash >> 56)), hash);
    } else {
        length = snprintf(path, size, "%s/files/%02x/%016llx.%zu", sd->root,
                          conv_uint(conv_i64(hash >> 56)), hash, slot);
    }

    return length < 0 || conv_size(length) >= size;
}


/*
 * Find the slot of a path: the file of the record which holds the path, or
 * else the first slot without a file.  Returns 0 and sets *found (nonzero if
 * the path has a record) and the record text in "record" when it was read;
 * returns nonzero when all slots are used by other paths.
 */
static int
find_slot(struct statedir *sd, const char *canonical, char *path, size_t size,
          int *found, struct statedir_record *record, char *message,
          size_t message_size)
{
    size_t slot;

    *found = 0;
    for (slot = 0; slot < STATEDIR_SLOTS; slot++) {
        char *bytes = NULL;
        size_t length = 0;
        int result;
        int first;

        if (record_file(sd, canonical, slot, path, size) != 0) {
            say(message, message_size, "The path is too long.");

            return 1;
        }
        result = read_whole(sd, path, &bytes, &length, message,
                            message_size);
        if (result == 1) {
            return 0;
        }
        if (result == 2) {
            return 1;
        }
        if (statedir_record_parse(record, bytes, length, &first) == 0 &&
            strcmp(record->path, canonical) == 0) {
            if (first != 0) {
                tell(sd, "state %s line %d: the line is bad; it is "
                     "skipped", path, first);
            }
            free(bytes);
            *found = 1;

            return 0;
        }
        free(bytes);
    }
    say(message, message_size, "%s: too many files with the same hash.",
        canonical);

    return 1;
}


enum statedir_status
statedir_record_get(struct statedir *sd, const char *path,
                    struct statedir_record *record, char *message,
                    size_t size)
{
    char canonical[PATH_MAX];
    char file[PATH_MAX];
    int found = 0;

    message[0] = '\0';
    if (sd->root[0] == '\0') {
        return STATEDIR_MISSING;
    }
    statedir_canonical(path, canonical, sizeof canonical);
    if (find_slot(sd, canonical, file, sizeof file, &found, record, message,
                  size) != 0) {
        return STATEDIR_ERROR;
    }

    return found != 0 ? STATEDIR_OK : STATEDIR_MISSING;
}


enum statedir_status
statedir_record_put(struct statedir *sd, struct statedir_record *record,
                    char *message, size_t size)
{
    char canonical[PATH_MAX];
    char file[PATH_MAX];
    struct statedir_record other;
    int found = 0;
    size_t length = 0;
    char *text;
    int result;

    message[0] = '\0';
    if (statedir_make(sd, message, size) != 0) {
        return STATEDIR_ERROR;
    }
    statedir_canonical(record->path, canonical, sizeof canonical);
    if (find_slot(sd, canonical, file, sizeof file, &found, &other, message,
                  size) != 0) {
        return STATEDIR_ERROR;
    }
    snprintf(record->path, sizeof record->path, "%s", canonical);
    text = statedir_record_text(record, &length);
    if (text == NULL) {
        say(message, size, "%s: out of memory", file);

        return STATEDIR_ERROR;
    }
    result = write_private(file, text, length, message, size);
    free(text);

    return result == 0 ? STATEDIR_OK : STATEDIR_ERROR;
}


/* ---- Pruning ---- */

static int
compare_names(const void *first, const void *second)
{
    const char *const *a = first;
    const char *const *b = second;

    return strcmp(*a, *b);
}


/* The names in a bucket directory, sorted, in a block from malloc (each name
 * is a block too). */
static char **
bucket_names(const char *directory, size_t *count)
{
    DIR *handle = opendir(directory);
    struct dirent *entry;
    char **names = NULL;
    size_t capacity = 0;

    *count = 0;
    if (handle == NULL) {
        return NULL;
    }
    while ((entry = readdir(handle)) != NULL) {
        char *copy;

        if (entry->d_name[0] == '.') {
            continue;
        }
        if (*count == capacity) {
            size_t bigger = capacity * 2 + 64;
            char **block = realloc(names, bigger * sizeof *names);

            if (block == NULL) {
                break;
            }
            names = block;
            capacity = bigger;
        }
        copy = malloc(strlen(entry->d_name) + 1);
        if (copy == NULL) {
            break;
        }
        memcpy(copy, entry->d_name, strlen(entry->d_name) + 1);
        names[*count] = copy;
        (*count)++;
    }
    closedir(handle);
    if (*count > 1) {
        qsort(names, *count, sizeof *names, compare_names);
    }

    return names;
}


static void
free_names(char **names, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(names[i]);
    }
    free(names);
}


/* The time of the last use of the record file, from its text or else the
 * time of the file. */
static long long
record_used(struct statedir *sd, const char *path)
{
    char *bytes = NULL;
    size_t length = 0;
    char message[PATH_MAX + 100];
    struct statedir_record record;
    struct stat info;
    int first;

    if (read_whole(sd, path, &bytes, &length, message, sizeof message) ==
        0) {
        int bad = statedir_record_parse(&record, bytes, length, &first);

        free(bytes);
        if (bad == 0 && record.used > 0) {
            return record.used;
        }
    }
    if (stat(path, &info) == 0) {
        return conv_ll(info.st_mtime);
    }

    return 0;
}


static void
read_cursor(struct statedir *sd, unsigned long *bucket, char *after,
            size_t size)
{
    char path[PATH_MAX];
    char *bytes = NULL;
    size_t length = 0;
    char message[PATH_MAX + 100];
    char *at;

    *bucket = 0;
    after[0] = '\0';
    if (join(path, sizeof path, sd->root, "/prune.txt") != 0 ||
        read_whole(sd, path, &bytes, &length, message, sizeof message) !=
        0) {
        return;
    }
    at = strstr(bytes, "bucket=");
    if (at != NULL && (at == bytes || at[-1] == '\n')) {
        unsigned long long number;
        const char *end;

        if (parse_number(at + 7, STATEDIR_BUCKETS - 1, &number, &end) == 0) {
            *bucket = number;
        }
    }
    at = strstr(bytes, "after=");
    if (at != NULL && (at == bytes || at[-1] == '\n')) {
        size_t i = 0;

        at += 6;
        while (at[i] != '\0' && at[i] != '\n' && i + 1 < size &&
               ((at[i] >= '0' && at[i] <= '9') ||
                (at[i] >= 'a' && at[i] <= 'f') || at[i] == '.')) {
            after[i] = at[i];
            i++;
        }
        after[i] = '\0';
    }
    free(bytes);
}


enum statedir_status
statedir_prune(struct statedir *sd, long long now, long days, size_t look,
               size_t *examined, size_t *removed, char *message, size_t size)
{
    unsigned long bucket;
    char after[64];
    size_t seen = 0;
    size_t gone = 0;
    size_t buckets = 0;
    char path[PATH_MAX];
    char text[160];
    int result;

    message[0] = '\0';
    if (examined != NULL) {
        *examined = 0;
    }
    if (removed != NULL) {
        *removed = 0;
    }
    if (days <= 0 || sd->root[0] == '\0') {
        return STATEDIR_OK;
    }
    read_cursor(sd, &bucket, after, sizeof after);
    while (seen < look && buckets < STATEDIR_PRUNE_BUCKETS) {
        char directory[PATH_MAX];
        char **names;
        size_t count = 0;
        size_t i;
        int more = 0;
        size_t prefix;

        if (join(directory, sizeof directory, sd->root, "/files/") != 0) {
            break;
        }
        prefix = strlen(directory);
        snprintf(directory + prefix, sizeof directory - prefix, "%02lx",
                 bucket);
        names = bucket_names(directory, &count);
        for (i = 0; i < count; i++) {
            long long used;

            if (strcmp(names[i], after) <= 0) {
                continue;
            }
            if (seen >= look) {
                more = 1;

                break;
            }
            if (snprintf(path, sizeof path, "%s/%s", directory, names[i]) >=
                conv_int(sizeof path)) {
                continue;
            }
            used = record_used(sd, path);
            seen++;
            snprintf(after, sizeof after, "%s", names[i]);
            if (now - used > conv_ll(days) * SECONDS_PER_DAY &&
                unlink(path) == 0) {
                gone++;
            }
        }
        free_names(names, count);
        if (more != 0) {
            break;
        }
        bucket = (bucket + 1) % STATEDIR_BUCKETS;
        after[0] = '\0';
        buckets++;
    }
    snprintf(text, sizeof text, "bucket=%lu\nafter=%s\n", bucket, after);
    if (join(path, sizeof path, sd->root, "/prune.txt") != 0) {
        return STATEDIR_ERROR;
    }
    result = write_private(path, text, strlen(text), message, size);
    if (examined != NULL) {
        *examined = seen;
    }
    if (removed != NULL) {
        *removed = gone;
    }

    return result == 0 ? STATEDIR_OK : STATEDIR_ERROR;
}


/* ---- The sessions of the projects ---- */

static int
session_file(const struct statedir *sd, const char *project, size_t slot,
             char *path, size_t size)
{
    unsigned long long hash = sd->hash(project);
    int length;

    if (slot == 0) {
        length = snprintf(path, size, "%s/projects/%016llx.txt", sd->root,
                          hash);
    } else {
        length = snprintf(path, size, "%s/projects/%016llx.%zu.txt",
                          sd->root, hash, slot);
    }

    return length < 0 || conv_size(length) >= size;
}


/* Whether the bytes of a session file name the project. */
static int
names_project(const char *bytes, const char *project)
{
    char line[PATH_MAX * 4 + 16];
    const char *at;
    size_t length;

    put_quoted(line, sizeof line, "project", project);
    length = strlen(line);
    at = bytes;
    while ((at = strstr(at, line)) != NULL) {
        if ((at == bytes || at[-1] == '\n') &&
            (at[length] == '\n' || at[length] == '\r' ||
             at[length] == '\0')) {
            return 1;
        }
        at += length;
    }

    return 0;
}


/* Find the slot of the project.  *found is nonzero if its file exists; the
 * bytes of the file are given in *bytes then (a block from malloc). */
static int
find_session(struct statedir *sd, const char *project, char *path,
             size_t size, int *found, char **bytes, size_t *length,
             char *message, size_t message_size)
{
    size_t slot;

    *found = 0;
    *bytes = NULL;
    for (slot = 0; slot < STATEDIR_SLOTS; slot++) {
        int result;

        if (session_file(sd, project, slot, path, size) != 0) {
            say(message, message_size, "The path is too long.");

            return 1;
        }
        result = read_whole(sd, path, bytes, length, message, message_size);
        if (result == 1) {
            return 0;
        }
        if (result == 2) {
            return 1;
        }
        if (names_project(*bytes, project) != 0) {
            *found = 1;

            return 0;
        }
        free(*bytes);
        *bytes = NULL;
    }
    say(message, message_size, "%s: too many projects with the same hash.",
        project);

    return 1;
}


int
statedir_session_path(struct statedir *sd, const char *project, char *path,
                      size_t size)
{
    char message[PATH_MAX + 100];
    char *bytes = NULL;
    size_t length = 0;
    int found = 0;
    int result = find_session(sd, project, path, size, &found, &bytes,
                              &length, message, sizeof message);

    free(bytes);

    return result;
}


enum statedir_status
statedir_session_load(struct statedir *sd, const char *project,
                      struct session_state *state, char *message,
                      size_t size)
{
    char path[PATH_MAX];
    char *bytes = NULL;
    size_t length = 0;
    int found = 0;
    size_t i;

    message[0] = '\0';
    if (sd->root[0] == '\0') {
        return STATEDIR_MISSING;
    }
    if (find_session(sd, project, path, sizeof path, &found, &bytes, &length,
                     message, size) != 0) {
        return STATEDIR_ERROR;
    }
    if (found == 0) {
        return STATEDIR_MISSING;
    }
    if (state_parse(state, bytes, length) != 0) {
        free(bytes);
        say(message, size, "%s: out of memory", path);

        return STATEDIR_ERROR;
    }
    if (state->newer != 0 || state_unusable(bytes, length) != 0) {
        int newer = state->newer;

        free(bytes);
        state_clear(state);
        put_aside(sd, path, newer);

        return STATEDIR_MISSING;
    }
    free(bytes);
    for (i = 0; i < state_problem_count(state); i++) {
        tell(sd, "state %s line %d: %s", path, state_problem(state, i)->line,
             state_problem(state, i)->text);
    }

    return STATEDIR_OK;
}


enum statedir_status
statedir_session_save(struct statedir *sd, struct session_state *state,
                      long long now, char *message, size_t size)
{
    char path[PATH_MAX];
    char *old = NULL;
    size_t old_length = 0;
    int found = 0;
    size_t length = 0;
    char *text;
    int result;

    message[0] = '\0';
    if (state->project == NULL) {
        say(message, size, "There is no project.");

        return STATEDIR_ERROR;
    }
    if (state->newer != 0) {
        say(message, size, "The state file has a newer version and is not "
            "overwritten.");

        return STATEDIR_ERROR;
    }
    if (statedir_make(sd, message, size) != 0) {
        return STATEDIR_ERROR;
    }
    if (find_session(sd, state->project, path, sizeof path, &found, &old,
                     &old_length, message, size) != 0) {
        return STATEDIR_ERROR;
    }
    free(old);
    text = state_text_parts(state, now, STATE_PART_HEADER | STATE_PART_PROJECT |
                            STATE_PART_FILES | STATE_PART_LAST |
                            STATE_PART_SECTIONS, &length);
    if (text == NULL) {
        say(message, size, "%s: out of memory", path);

        return STATEDIR_ERROR;
    }
    result = write_private(path, text, length, message, size);
    free(text);
    if (result != 0) {
        return STATEDIR_ERROR;
    }
    state->has_time = 1;
    state->saved = now;

    return STATEDIR_OK;
}


/* ---- The global files ---- */

static int
read_part(struct statedir *sd, const char *name, struct session_state *part,
          char *message, size_t size)
{
    char path[PATH_MAX];
    char *bytes = NULL;
    size_t length = 0;
    int result;
    size_t i;

    if (join(path, sizeof path, sd->root, name) != 0) {
        say(message, size, "The path is too long.");

        return 2;
    }
    result = read_whole(sd, path, &bytes, &length, message, size);
    if (result != 0) {
        return result;
    }
    if (state_parse(part, bytes, length) != 0) {
        free(bytes);
        say(message, size, "%s: out of memory", path);

        return 2;
    }
    if (part->newer != 0 || state_unusable(bytes, length) != 0) {
        int newer = part->newer;

        free(bytes);
        state_clear(part);
        put_aside(sd, path, newer);

        return 1;
    }
    free(bytes);
    for (i = 0; i < state_problem_count(part); i++) {
        tell(sd, "state %s line %d: %s", path, state_problem(part, i)->line,
             state_problem(part, i)->text);
    }

    return 0;
}


/* Copy the histories and the search settings of "from" into "to". */
static void
copy_histories(struct session_state *to, const struct session_state *from)
{
    size_t i;
    size_t j;

    for (i = 0; i < from->history_count; i++) {
        for (j = 0; j < from->histories[i].entries.count; j++) {
            state_history_add(to, from->histories[i].name,
                              from->histories[i].entries.items[j]);
        }
    }
    if (from->has_search != 0) {
        state_search_set(to, from->search_pattern, from->search_replacement,
                         from->search_regex, from->search_case,
                         from->search_block, from->search_backward);
    }
}


enum statedir_status
statedir_global_load(struct statedir *sd, struct session_state *state,
                     char *message, size_t size)
{
    struct session_state part;
    int result;

    message[0] = '\0';
    if (sd->root[0] == '\0') {
        return STATEDIR_MISSING;
    }
    state->history_limit = sd->history_lines;
    state_init(&part);
    part.history_limit = sd->history_lines;
    result = read_part(sd, "/history.txt", &part, message, size);
    if (result == 0) {
        copy_histories(state, &part);
    } else if (result == 1) {
        message[0] = '\0';
    }
    state_free(&part);
    if (result >= 2) {
        return STATEDIR_ERROR;
    }
    state_init(&part);
    result = read_part(sd, "/scrap.txt", &part, message, size);
    if (result == 0 && part.has_scrap != 0) {
        state_scrap_set(state, part.scrap_type, part.scrap_text,
                        part.scrap_length);
    } else if (result == 1) {
        message[0] = '\0';
    }
    state_free(&part);

    return result >= 2 ? STATEDIR_ERROR : STATEDIR_OK;
}


/* Whether a history of ours has the text. */
static int
has_entry(const struct state_list *list, const char *text)
{
    size_t i;

    for (i = 0; list != NULL && i < list->count; i++) {
        if (strcmp(list->items[i], text) == 0) {
            return 1;
        }
    }

    return 0;
}


enum statedir_status
statedir_global_save(struct statedir *sd, const struct session_state *state,
                     long long now, char *message, size_t size)
{
    char path[PATH_MAX];
    struct session_state disk;
    struct session_state merged;
    int lock;
    int result;
    size_t i;
    size_t j;
    size_t length = 0;
    char *text;
    enum statedir_status status = STATEDIR_OK;

    message[0] = '\0';
    if (statedir_make(sd, message, size) != 0) {
        return STATEDIR_ERROR;
    }
    if (join(path, sizeof path, sd->root, "/history.lock") != 0) {
        say(message, size, "The path is too long.");

        return STATEDIR_ERROR;
    }
    lock = open(path, O_RDWR | O_CREAT, 0600);
    if (lock < 0) {
        say(message, size, "%s: %s", path, strerror(errno));

        return STATEDIR_ERROR;
    }
    if (flock(lock, sd->lock_try != 0 ? LOCK_EX | LOCK_NB : LOCK_EX) != 0) {
        say(message, size, "%s: %s", path, oserr_would_block(errno) != 0 ?
            "the history file is locked by another lmsb" : strerror(errno));
        close(lock);

        return STATEDIR_ERROR;
    }
    state_init(&disk);
    state_init(&merged);
    disk.history_limit = sd->history_lines;
    merged.history_limit = sd->history_lines;
    result = read_part(sd, "/history.txt", &disk, message, size);
    if (result >= 2) {
        status = STATEDIR_ERROR;
    } else {
        message[0] = '\0';
        /* The lines of the file which this lmsb does not hold come first,
         * then its own lines, the newest last. */
        for (i = 0; i < disk.history_count; i++) {
            const struct state_list *ours =
                state_history_get(state, disk.histories[i].name);

            for (j = 0; j < disk.histories[i].entries.count; j++) {
                if (has_entry(ours, disk.histories[i].entries.items[j]) ==
                    0) {
                    state_history_add(&merged, disk.histories[i].name,
                                      disk.histories[i].entries.items[j]);
                }
            }
        }
        copy_histories(&merged, state);
        if (state->has_search == 0 && disk.has_search != 0) {
            state_search_set(&merged, disk.search_pattern,
                             disk.search_replacement, disk.search_regex,
                             disk.search_case, disk.search_block,
                             disk.search_backward);
        }
        text = state_text_parts(&merged, now, STATE_PART_HEADER |
                                STATE_PART_SEARCH | STATE_PART_HISTORY,
                                &length);
        if (text == NULL) {
            say(message, size, "%s: out of memory", path);
            status = STATEDIR_ERROR;
        } else {
            if (join(path, sizeof path, sd->root, "/history.txt") != 0 ||
                write_private(path, text, length, message, size) != 0) {
                status = STATEDIR_ERROR;
            }
            free(text);
        }
    }
    state_free(&disk);
    state_free(&merged);
    flock(lock, LOCK_UN);
    close(lock);
    if (status != STATEDIR_OK || state->has_scrap == 0) {
        return status;
    }
    text = state_text_parts(state, now, STATE_PART_HEADER | STATE_PART_SCRAP,
                            &length);
    if (text == NULL) {
        say(message, size, "out of memory");

        return STATEDIR_ERROR;
    }
    if (join(path, sizeof path, sd->root, "/scrap.txt") != 0 ||
        write_private(path, text, length, message, size) != 0) {
        status = STATEDIR_ERROR;
    }
    free(text);

    return status;
}


int
statedir_old_path(const char *project, char *path, size_t size)
{
    return join(path, size, strcmp(project, "/") == 0 ? "" : project,
                "/.b/session");
}
