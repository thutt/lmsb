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
 * The primitives of the directory editor.  See macro_dir.h.
 *
 * Safety rules which the code keeps.  A symbolic link is never followed by
 * delete_file or by copy_file: a link is removed as a link and copied as a
 * link.  delete_file refuses an empty name, the root and any name whose last
 * part is "." or "..".  A tree which is copied or deleted is limited to 64
 * levels, and a tree which is copied into itself skips the new directory, so
 * neither can run for ever.
 */

#define _XOPEN_SOURCE 700

#include "macro_dir.h"

#include "bufferlist.h"
#include "dircache.h"
#include "macro_core.h"
#include "remdir.h"
#include "keytable.h"
#include "macro_keys.h"
#include "conv.h"

#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_ENTRIES 100000
#define MAX_DEPTH 64
#define COPY_BLOCK 65536
#define TEXT_SIZE (PATH_MAX + 320)

#define FLAG_HIDDEN 1
#define FLAG_DIRS_FIRST 2
#define FLAG_SORT_SHIFT 2
#define FLAG_DOTS 16
#define FLAG_PARENT 32          /* Read by dir_layout only. */

#define COPY_OVERWRITE 1
#define COPY_RECURSIVE 2

#define DELETE_RECURSIVE 1

enum sort_key {
    SORT_NAME,
    SORT_TIME,
    SORT_SIZE,
    SORT_EXTENSION
};

struct entry {
    char name[NAME_MAX + 1];
    char type;
    mode_t mode;
    uid_t user;
    long long size;
    time_t modified;
    int known;
    int remote;                 /* Owner and target are text (item C167). */
    char owner[REMDIR_OWNER];
    char target[REMDIR_TARGET];
};

static char error_text[TEXT_SIZE];


/* The system calls. */

static int
real_open(const char *path, int flags, mode_t mode)
{
    return open(path, flags, mode);
}


static int
real_owner(uid_t user, char *name, size_t size)
{
    struct passwd record;
    struct passwd *found = NULL;
    char buffer[1024];
    unsigned long number = user;

    if (getpwuid_r(user, &record, buffer, sizeof buffer, &found) == 0 &&
        found != NULL) {
        snprintf(name, size, "%s", found->pw_name);

        return 0;
    }
    snprintf(name, size, "%lu", number);

    return 1;
}


static const struct dir_ops real_ops = {
    opendir, readdir, closedir, lstat, stat, rename, mkdir, unlink, rmdir,
    chmod, readlink, symlink, real_open, read, write, close, real_owner
};

static const struct dir_ops *ops = &real_ops;


void
macro_dir_set_ops(const struct dir_ops *table)
{
    ops = table != NULL ? table : &real_ops;
}


const struct dir_ops *
macro_dir_real_ops(void)
{
    return &real_ops;
}


/* The text of the last failure. */

static void
clear_error(void)
{
    error_text[0] = '\0';
}


/* Keep the reason: the path, a colon and the text of the error number. */
static void
set_error(const char *path, int number)
{
    snprintf(error_text, sizeof error_text, "%s: %s", path,
             strerror(number));
}


/* Keep a reason which is a sentence. */
static void
set_reason(const char *path, const char *reason)
{
    snprintf(error_text, sizeof error_text, "%s: %s", path, reason);
}


/* Keep a reason which came from the other end: the name and the text are cut
 * so that both fit. */
static void
set_trimmed(const char *path, const char *text)
{
    snprintf(error_text, sizeof error_text, "%.3500s: %.400s", path, text);
}


void
macro_dir_clear_error(void)
{
    clear_error();
}


void
macro_dir_set_error(const char *path, int number)
{
    set_error(path, number);
}


/* Put "directory/name" into "out"; returns nonzero if it does not fit. */
static int
join(char *out, size_t size, const char *directory, const char *name)
{
    size_t length = strlen(directory);
    int written;
    size_t needed;

    if (length > 0 && directory[length - 1] == '/') {
        written = snprintf(out, size, "%s%s", directory, name);
    } else {
        written = snprintf(out, size, "%s/%s", directory, name);
    }
    if (written < 0) {
        return 1;
    }
    needed = conv_size(written);

    return needed >= size;
}


/* A number which a primitive got, kept in 0 to limit, else limit. */
static int
small_arg(const struct macro_call *call, size_t n, int limit)
{
    int64_t value = macro_arg_int(call, n);

    if (value < 0) {
        return 0;
    }
    if (value > limit) {
        return limit;
    }

    return value & INT_MAX;
}


/* Text for the lists. */

static char
type_letter(mode_t mode)
{
    if (S_ISDIR(mode) != 0) {
        return 'd';
    }
    if (S_ISLNK(mode) != 0) {
        return 'l';
    }
    if (S_ISCHR(mode) != 0) {
        return 'c';
    }
    if (S_ISBLK(mode) != 0) {
        return 'b';
    }
    if (S_ISFIFO(mode) != 0) {
        return 'p';
    }
    if (S_ISSOCK(mode) != 0) {
        return 's';
    }

    return '-';
}


/* The ten characters of ls -l: the type, then three times rwx with s, S, t
 * and T for the special bits. */
static void
mode_text(char type, mode_t mode, char *text)
{
    static const mode_t bits[9] = {
        S_IRUSR, S_IWUSR, S_IXUSR, S_IRGRP, S_IWGRP, S_IXGRP, S_IROTH,
        S_IWOTH, S_IXOTH
    };
    static const char letters[] = "rwxrwxrwx";
    size_t i;

    text[0] = type;
    for (i = 0; i < 9; i++) {
        text[i + 1] = (mode & bits[i]) != 0 ? letters[i] : '-';
    }
    if ((mode & S_ISUID) != 0) {
        text[3] = text[3] == 'x' ? 's' : 'S';
    }
    if ((mode & S_ISGID) != 0) {
        text[6] = text[6] == 'x' ? 's' : 'S';
    }
    if ((mode & S_ISVTX) != 0) {
        text[9] = text[9] == 'x' ? 't' : 'T';
    }
    text[10] = '\0';
}


/* "YYYY-MM-DD HH:MM" in local time; empty if the time is not known. */
static void
time_text(time_t when, int known, char *text, size_t size)
{
    struct tm parts;

    text[0] = '\0';
    if (known == 0 || localtime_r(&when, &parts) == NULL) {
        return;
    }
    if (strftime(text, size, "%Y-%m-%d %H:%M", &parts) == 0) {
        text[0] = '\0';
    }
}


/* The text of one column of an entry: 0 name, 1 mode, 2 owner, 3 size, 4
 * time. */
static void
column_text(const struct entry *entry, int column, char *text, size_t size)
{
    if (column == 0) {
        snprintf(text, size, "%s", entry->name);
    } else if (column == 1) {
        if (entry->known != 0) {
            char mode[11];

            mode_text(entry->type, entry->mode, mode);
            snprintf(text, size, "%s", mode);
        } else {
            snprintf(text, size, "?---------");
        }
    } else if (column == 2) {
        if (entry->remote != 0) {
            snprintf(text, size, "%s", entry->known != 0 ? entry->owner : "?");
        } else if (entry->known != 0) {
            ops->owner(entry->user, text, size);
        } else {
            snprintf(text, size, "?");
        }
    } else if (column == 3) {
        snprintf(text, size, "%lld", entry->size);
    } else {
        time_text(entry->modified, entry->known, text, size);
    }
}


/* Set the variable "n" to a list of strings made by the callback-less loop
 * of the caller; an empty list when "count" is zero. */
static int
out_column(struct macro_call *call, size_t n, const struct entry *entries,
           size_t count, int column)
{
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;
        char text[TEXT_SIZE];

        column_text(&entries[i], column, text, sizeof text);
        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, text) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
        macro_value_clear(&item);
    }
    rc = macro_out_value(call, n, &list);
    macro_value_clear(&list);

    return rc;
}


/* The extension of a name: the text after the last dot which is not the
 * first character, else empty. */
static const char *
extension_of(const char *name)
{
    const char *dot = strrchr(name, '.');

    if (dot == NULL || dot == name) {
        return "";
    }

    return dot + 1;
}


static int sort_flags;


/* The order of the entries: directories first if asked, then the key chosen
 * (the newest, the largest, or the extension), and the name in every case
 * (bytes, as strcmp compares them). */
static int
compare_entries(const void *left, const void *right)
{
    const struct entry *a = left;
    const struct entry *b = right;
    int key = (sort_flags >> FLAG_SORT_SHIFT) & 3;
    int order;

    if ((sort_flags & FLAG_DIRS_FIRST) != 0 && a->type != b->type) {
        if (a->type == 'd') {
            return -1;
        }
        if (b->type == 'd') {
            return 1;
        }
    }
    if (key == SORT_TIME && a->modified != b->modified) {
        return a->modified > b->modified ? -1 : 1;
    }
    if (key == SORT_SIZE && a->size != b->size) {
        return a->size > b->size ? -1 : 1;
    }
    if (key == SORT_EXTENSION) {
        order = strcmp(extension_of(a->name), extension_of(b->name));
        if (order != 0) {
            return order;
        }
    }

    return strcmp(a->name, b->name);
}


/* Fill the entry of a name of a directory from the file itself. */
static void
fill_entry(struct entry *entry, const char *path, const char *name)
{
    char full[PATH_MAX];
    struct stat info;

    memset(entry, 0, sizeof *entry);
    snprintf(entry->name, sizeof entry->name, "%s", name);
    entry->type = '?';
    if (join(full, sizeof full, path, entry->name) == 0 &&
        ops->lstat(full, &info) == 0) {
        entry->known = 1;
        entry->type = type_letter(info.st_mode);
        entry->mode = info.st_mode;
        entry->user = info.st_uid;
        entry->size = info.st_size;
        entry->modified = info.st_mtime;
    }
}


/* Put a remote entry into an entry of the lists. */
static void
take_remote(struct entry *entry, const struct dircache_entry *from)
{
    memset(entry, 0, sizeof *entry);
    snprintf(entry->name, sizeof entry->name, "%s", from->name);
    entry->type = from->type;
    entry->mode = from->mode;
    entry->size = from->size;
    entry->modified = from->modified;
    entry->known = from->known;
    entry->remote = 1;
    snprintf(entry->owner, sizeof entry->owner, "%s", from->owner);
    snprintf(entry->target, sizeof entry->target, "%s", from->target);
}


/* Make a change on the other end; returns 1 for success, 0 with the reason
 * kept. */
static int
remote_change(const char *kind, const char *from, const char *to)
{
    char message[512];

    if (remdir_change(kind, from, to, message, sizeof message) != 0) {
        set_trimmed(from, message);

        return 0;
    }

    /* What the macros read before is not what is there now. */
    dircache_forget_parent(from);
    dircache_forget(from);
    if (to != NULL && strcmp(kind, "chmod") != 0) {
        dircache_forget_parent(to);
        dircache_forget(to);
    }

    return 1;
}


/* Read a directory on another computer: the macros which serve it have
 * given its entries to dircache_put before (the editor cannot wait for the
 * other end). */
static int
read_remote_entries(const char *path, int flags, struct entry **result,
                    size_t *total)
{
    const struct dircache_dir *list;
    struct entry *entries;
    size_t count = 0;
    size_t i;
    size_t room;

    *result = NULL;
    *total = 0;
    list = dircache_get(path);
    if (list == NULL) {
        set_reason(path, "the directory has not been read yet");

        return 1;
    }
    if (list->error[0] != '\0') {
        set_trimmed(path, list->error);

        return 1;
    }
    room = list->count + 2;
    if (room > MAX_ENTRIES) {
        set_reason(path, "too many entries");

        return 1;
    }
    entries = calloc(room, sizeof *entries);
    if (entries == NULL) {
        set_reason(path, "out of memory");

        return 1;
    }
    if ((flags & FLAG_DOTS) != 0) {
        size_t k;

        for (k = 0; k < 2; k++) {
            struct dircache_entry dot;

            memset(&dot, 0, sizeof dot);
            snprintf(dot.name, sizeof dot.name, "%s", k == 0 ? "." : "..");
            dot.type = 'd';
            dot.mode = S_IFDIR | 0755;
            take_remote(&entries[count], &dot);
            count++;
        }
    }
    for (i = 0; i < list->count; i++) {
        if (strcmp(list->entry[i].name, ".") == 0 ||
            strcmp(list->entry[i].name, "..") == 0) {
            continue;
        }
        if (list->entry[i].name[0] == '.' &&
            (flags & (FLAG_HIDDEN | FLAG_DOTS)) == 0) {
            continue;
        }
        take_remote(&entries[count], &list->entry[i]);
        count++;
    }
    sort_flags = flags;
    if (count > 1) {
        qsort(entries, count, sizeof *entries, compare_entries);
    }
    *result = entries;
    *total = count;

    return 0;
}


/* Read a directory into an array of entries (from malloc, to be freed).
 * Returns zero and the count, or nonzero with the reason kept. */
static int
read_entries(const char *path, int flags, struct entry **result,
             size_t *total)
{
    struct entry *entries = NULL;
    size_t count = 0;
    size_t capacity = 0;
    DIR *dir;
    struct dirent *item;

    if (remote_is_name(path) != 0) {
        return read_remote_entries(path, flags, result, total);
    }
    dir = ops->opendir(path);
    *result = NULL;
    *total = 0;
    if (dir == NULL) {
        set_error(path, errno);

        return 1;
    }
    for (;;) {
        int dots;

        errno = 0;
        item = ops->readdir(dir);
        if (item == NULL) {
            if (errno != 0) {
                set_error(path, errno);
                ops->closedir(dir);
                free(entries);

                return 1;
            }
            break;
        }
        dots = strcmp(item->d_name, ".") == 0 ||
               strcmp(item->d_name, "..") == 0;
        if (dots != 0 && (flags & FLAG_DOTS) == 0) {
            continue;
        }
        if (dots == 0 && item->d_name[0] == '.' &&
            (flags & (FLAG_HIDDEN | FLAG_DOTS)) == 0) {
            continue;
        }
        if (count >= MAX_ENTRIES) {
            set_reason(path, "too many entries");
            ops->closedir(dir);
            free(entries);

            return 1;
        }
        if (count == capacity) {
            size_t more = capacity == 0 ? 64 : capacity * 2;
            struct entry *bigger = realloc(entries, more * sizeof *entries);

            if (bigger == NULL) {
                set_reason(path, "out of memory");
                ops->closedir(dir);
                free(entries);

                return 1;
            }
            entries = bigger;
            capacity = more;
        }
        fill_entry(&entries[count], path, item->d_name);
        count++;
    }
    ops->closedir(dir);
    sort_flags = flags;
    if (count > 1) {
        qsort(entries, count, sizeof *entries, compare_entries);
    }
    *result = entries;
    *total = count;

    return 0;
}


/* dir_list (path, out names, out modes, out owners, out sizes, out times,
 * flags): see macro_dir.h and the reference.  Returns the number of entries
 * or -1; the lists are empty after a failure. */
static int
prim_dir_list(struct macro_call *call)
{
    struct entry *entries = NULL;
    size_t count = 0;
    int flags = small_arg(call, 6, 255);
    int failed;
    int column;

    clear_error();
    failed = read_entries(macro_arg_string(call, 0), flags, &entries, &count);
    for (column = 0; column < 5; column++) {
        if (out_column(call, conv_size(column + 1), entries, count,
                       column) != 0) {
            free(entries);

            return 1;
        }
    }
    free(entries);
    if (failed != 0) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, conv_i64(count));
}


/* Add the name to the list, with a slash after it for a directory. */
static int
append_name(struct macro_value *list, const char *name, int is_dir)
{
    struct macro_value item;
    char text[NAME_MAX + 2];
    int rc;

    snprintf(text, sizeof text, "%s%s", name, is_dir != 0 ? "/" : "");
    memset(&item, 0, sizeof item);
    rc = macro_value_set_string(&item, text) != 0 ||
        macro_list_append(list->list, &item) != 0;
    macro_value_clear(&item);

    return rc;
}


/* Whether the entry of a local directory is a directory, a link to one
 * included: the type which readdir gave is enough unless it is a link or
 * unknown. */
static int
entry_is_directory(const char *path, const struct dirent *item)
{
    char full[PATH_MAX];
    struct stat info;

#ifdef DT_DIR
    if (item->d_type == DT_DIR) {
        return 1;
    }
    if (item->d_type != DT_LNK && item->d_type != DT_UNKNOWN) {
        return 0;
    }
#endif

    return join(full, sizeof full, path, item->d_name) == 0 &&
        ops->stat(full, &info) == 0 && S_ISDIR(info.st_mode) != 0;
}


/* The names of a directory on another computer, from its cache. */
static int
remote_names(const char *path, int flags, struct macro_value *list)
{
    const struct dircache_dir *cached = dircache_get(path);
    size_t i;

    if (cached == NULL) {
        set_reason(path, "the directory has not been read yet");

        return 1;
    }
    if (cached->error[0] != '\0') {
        set_trimmed(path, cached->error);

        return 1;
    }
    for (i = 0; i < cached->count; i++) {
        const struct dircache_entry *entry = &cached->entry[i];

        if (strcmp(entry->name, ".") == 0 || strcmp(entry->name, "..") == 0 ||
            (entry->name[0] == '.' && (flags & FLAG_HIDDEN) == 0)) {
            continue;
        }
        if (append_name(list, entry->name, entry->type == 'd' ||
                        (entry->type == 'l' && entry->followed == 'd')) != 0) {
            set_reason(path, "out of memory");

            return 1;
        }
    }

    return 0;
}


/* The names of a local directory. */
static int
local_names(const char *path, int flags, struct macro_value *list)
{
    DIR *dir = ops->opendir(path);
    struct dirent *item;

    if (dir == NULL) {
        set_error(path, errno);

        return 1;
    }
    for (;;) {
        errno = 0;
        item = ops->readdir(dir);
        if (item == NULL) {
            break;
        }
        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0 ||
            (item->d_name[0] == '.' && (flags & FLAG_HIDDEN) == 0)) {
            continue;
        }
        if (list->list->count >= MAX_ENTRIES) {
            set_reason(path, "too many entries");
            ops->closedir(dir);

            return 1;
        }
        if (append_name(list, item->d_name,
                        entry_is_directory(path, item)) != 0) {
            set_reason(path, "out of memory");
            ops->closedir(dir);

            return 1;
        }
    }
    if (errno != 0) {
        set_error(path, errno);
        ops->closedir(dir);

        return 1;
    }
    ops->closedir(dir);

    return 0;
}


/*
 * dir_names (path, out names, flags): the names of a directory, in no
 * order, with a slash after the name of a directory (a link to one too), and
 * nothing else about them, for the macros which only need the names (the
 * completion of a name).  Flag 1 lists the names which start with a dot (not
 * "." and ".."). Returns the number of names or -1 with the reason kept.  It
 * is much faster than dir_list, which looks at every file.
 */
static int
prim_dir_names(struct macro_call *call)
{
    struct macro_value list;
    int flags = small_arg(call, 2, 255);
    const char *path = macro_arg_string(call, 0);
    int failed;
    int rc;

    clear_error();
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    failed = remote_is_name(path) != 0 ? remote_names(path, flags, &list) :
        local_names(path, flags, &list);
    if (failed != 0) {
        macro_value_clear(&list);
        memset(&list, 0, sizeof list);
        macro_value_set_list(&list);
    }
    rc = macro_out_value(call, 1, &list);
    if (rc == 0) {
        rc = macro_return_int(call, failed != 0 ? -1 :
                              conv_i64(list.list->count));
    }
    macro_value_clear(&list);

    return rc;
}


/* Set the variable "n" to a list made of the given strings. */
static int
out_strings(struct macro_call *call, size_t n, const char *const *texts,
            size_t count)
{
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, texts[i]) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
        macro_value_clear(&item);
    }
    rc = macro_out_value(call, n, &list);
    macro_value_clear(&list);

    return rc;
}


/* The last part of a path, without trailing slashes; "/" for the root. */
static void
base_name(const char *path, char *name, size_t size)
{
    size_t length = strlen(path);
    size_t start;
    size_t span;

    while (length > 1 && path[length - 1] == '/') {
        length--;
    }
    if (length == 1 && path[0] == '/') {
        snprintf(name, size, "/");

        return;
    }
    start = length;
    while (start > 0 && path[start - 1] != '/') {
        start--;
    }
    span = length - start;
    if (span >= size) {
        span = size - 1;
    }
    memcpy(name, path + start, span);
    name[span] = '\0';
}


/* The layout of a dired buffer. */

#define LAYOUT_MAX_ENTRIES 20000
#define LAYOUT_MAX_BYTES 1000000
#define LAYOUT_CHUNK 60000

/* A growing text. */
struct text {
    char *data;
    size_t length;
    size_t capacity;
};


static void
text_free(struct text *text)
{
    free(text->data);
    text->data = NULL;
    text->length = 0;
    text->capacity = 0;
}


/* Add bytes; returns nonzero if memory is short. */
static int
text_add(struct text *text, const char *bytes, size_t length)
{
    if (text->length + length + 1 > text->capacity) {
        size_t more = text->capacity == 0 ? 4096 : text->capacity;
        char *bigger;

        while (more < text->length + length + 1) {
            more *= 2;
        }
        bigger = realloc(text->data, more);
        if (bigger == NULL) {
            return 1;
        }
        text->data = bigger;
        text->capacity = more;
    }
    memcpy(text->data + text->length, bytes, length);
    text->length += length;
    text->data[text->length] = '\0';

    return 0;
}


static int
text_add_string(struct text *text, const char *string)
{
    return text_add(text, string, strlen(string));
}


/* Add a name as it is shown: a line feed is written as \n. */
static int
text_add_shown(struct text *text, const char *name)
{
    size_t i;

    for (i = 0; name[i] != '\0'; i++) {
        if (name[i] == '\n') {
            if (text_add_string(text, "\\n") != 0) {
                return 1;
            }
        } else if (text_add(text, name + i, 1) != 0) {
            return 1;
        }
    }

    return 0;
}


/* Add blanks. */
static int
text_add_blanks(struct text *text, size_t count)
{
    while (count > 0) {
        if (text_add(text, " ", 1) != 0) {
            return 1;
        }
        count--;
    }

    return 0;
}


/* Put the entry ".." in front of the entries of a directory; the root has
 * none.  Returns nonzero if memory is short. */
static int
add_parent(struct entry **entries, size_t *count, const char *path)
{
    struct entry *bigger;

    size_t prefix = remdir_prefix(path);

    if (strcmp(path + prefix, "/") == 0) {
        return 0;
    }
    bigger = realloc(*entries, (*count + 1) * sizeof *bigger);
    if (bigger == NULL) {
        return 1;
    }
    memmove(bigger + 1, bigger, *count * sizeof *bigger);
    if (prefix != 0) {
        struct dircache_entry up;
        const struct dircache_dir *dir = dircache_get(path);
        size_t k;

        memset(&up, 0, sizeof up);
        up.type = 'd';
        up.mode = S_IFDIR | 0755;
        for (k = 0; dir != NULL && k < dir->count; k++) {
            if (strcmp(dir->entry[k].name, "..") == 0) {
                up = dir->entry[k];
            }
        }
        snprintf(up.name, sizeof up.name, "..");
        take_remote(&bigger[0], &up);
    } else {
        fill_entry(&bigger[0], path, "..");
    }
    *entries = bigger;
    (*count)++;

    return 0;
}


/* A mark which a name had before: the old names are joined with slashes and
 * the old marks have one character for each of them. */
static char
old_mark_of(const char *name, const char *old_names, const char *old_marks)
{
    size_t index = 0;
    const char *at = old_names;
    size_t length = strlen(name);

    if (old_marks[0] == '\0') {
        return ' ';
    }
    for (;;) {
        size_t span = strcspn(at, "/");

        if (old_marks[index] == '\0') {
            return ' ';
        }
        if (span == length && strncmp(at, name, length) == 0) {
            return old_marks[index];
        }
        if (at[span] == '\0') {
            return ' ';
        }
        at += span + 1;
        index++;
    }
}


/* Whether a name matches a pattern as dir_match says (empty: all). */
static int
name_matches(const char *pattern, const char *name)
{
    if (pattern[0] == '\0') {
        return 1;
    }
    if (strpbrk(pattern, "*?[") == NULL) {
        return strstr(name, pattern) != NULL;
    }

    return fnmatch(pattern, name, 0) == 0;
}


/* Put the chunks of text (each ends with a line end) into the list "n". */
static int
out_chunks(struct macro_call *call, size_t n, struct text *text)
{
    struct macro_value list;
    size_t at = 0;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    while (at < text->length) {
        struct macro_value item;
        size_t end = at + LAYOUT_CHUNK;
        char saved;

        if (end >= text->length) {
            end = text->length;
        } else {
            while (end > at && text->data[end - 1] != '\n') {
                end--;
            }
            if (end == at) {
                end = at + LAYOUT_CHUNK;
            }
        }
        saved = text->data[end];
        text->data[end] = '\0';
        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, text->data + at) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            text->data[end] = saved;
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
        text->data[end] = saved;
        macro_value_clear(&item);
        at = end;
    }
    rc = macro_out_value(call, n, &list);
    macro_value_clear(&list);

    return rc;
}


/*
 * dir_layout (path, flags, pattern, old_names, old_marks, out text,
 * out names, out marks, out column): lay out the entries of a directory for a
 * dired buffer.  The flags are those of dir_list, and 32 puts the entry ".."
 * first (not at the root), whatever the pattern and the order; the pattern
 * keeps the names which dir_match accepts (empty: all).  "text" gets the
 * lines of the entries, in chunks (a list of strings, each of whole lines):
 * the mark, the mode, the owner, the size (right aligned), the time and the
 * name (a line feed in it as \n; "/" after a directory; " -> target" after a
 * link), the columns as wide as their widest entry.  "names" gets the names
 * of the entries joined with slashes, "marks" one mark for each entry (the
 * mark which the name had in old_names and old_marks, else a blank), and
 * "column" the column where the names start (from 1).  Returns the number of
 * entries, or -1 with the reason kept (at most 20000 entries are shown).
 */
static int
prim_dir_layout(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    int flags = small_arg(call, 1, 255);
    const char *pattern = macro_arg_string(call, 2);
    const char *old_names = macro_arg_string(call, 3);
    const char *old_marks = macro_arg_string(call, 4);
    struct entry *entries = NULL;
    struct text lines = { NULL, 0, 0 };
    struct text names = { NULL, 0, 0 };
    struct text marks = { NULL, 0, 0 };
    size_t count = 0;
    size_t kept = 0;
    size_t i;
    size_t owner_width = 0;
    size_t size_width = 0;
    int failed = 0;

    clear_error();
    if (old_marks[strspn(old_marks, " ")] == '\0') {
        old_marks = "";
    }
    if (read_entries(path, flags, &entries, &count) != 0) {
        return macro_return_int(call, -1);
    }
    for (i = 0; i < count; i++) {
        if (name_matches(pattern, entries[i].name) != 0) {
            if (kept != i) {
                entries[kept] = entries[i];
            }
            kept++;
        }
    }
    count = kept;
    if (count > LAYOUT_MAX_ENTRIES) {
        set_reason(path, "too many entries to show (the limit is 20000)");
        free(entries);

        return macro_return_int(call, -1);
    }
    if ((flags & FLAG_PARENT) != 0 &&
        add_parent(&entries, &count, path) != 0) {
        set_reason(path, "out of memory");
        free(entries);

        return macro_return_int(call, -1);
    }
    for (i = 0; i < count; i++) {
        char owner[TEXT_SIZE];
        char size[32];
        size_t length;

        column_text(&entries[i], 2, owner, sizeof owner);
        column_text(&entries[i], 3, size, sizeof size);
        length = strlen(owner);
        if (length > owner_width) {
            owner_width = length;
        }
        length = strlen(size);
        if (length > size_width) {
            size_width = length;
        }
    }
    for (i = 0; i < count && failed == 0; i++) {
        const struct entry *entry = &entries[i];
        char owner[TEXT_SIZE];
        char size[32];
        char mode[TEXT_SIZE];
        char when[TEXT_SIZE];
        char mark[2];

        column_text(entry, 1, mode, sizeof mode);
        column_text(entry, 2, owner, sizeof owner);
        column_text(entry, 3, size, sizeof size);
        column_text(entry, 4, when, sizeof when);
        mark[0] = old_mark_of(entry->name, old_names, old_marks);
        mark[1] = '\0';
        failed = text_add_string(&lines, mark) != 0 ||
                 text_add_string(&lines, " ") != 0 ||
                 text_add_string(&lines, mode) != 0 ||
                 text_add_string(&lines, " ") != 0 ||
                 text_add_string(&lines, owner) != 0 ||
                 text_add_blanks(&lines, owner_width - strlen(owner)) != 0 ||
                 text_add_string(&lines, " ") != 0 ||
                 text_add_blanks(&lines, size_width - strlen(size)) != 0 ||
                 text_add_string(&lines, size) != 0 ||
                 text_add_string(&lines, " ") != 0 ||
                 text_add_string(&lines, when) != 0 ||
                 text_add_blanks(&lines, 16 - strlen(when)) != 0 ||
                 text_add_string(&lines, " ") != 0 ||
                 text_add_shown(&lines, entry->name) != 0;
        if (failed == 0 && entry->type == 'd') {
            failed = text_add_string(&lines, "/") != 0;
        }
        if (failed == 0 && entry->type == 'l' && entry->remote != 0) {
            if (entry->target[0] != '\0') {
                failed = text_add_string(&lines, " -> ") != 0 ||
                         text_add_shown(&lines, entry->target) != 0;
            }
        } else if (failed == 0 && entry->type == 'l') {
            char full[PATH_MAX];
            char target[PATH_MAX];
            ssize_t length;

            if (join(full, sizeof full, path, entry->name) == 0) {
                length = ops->readlink(full, target, sizeof target - 1);
                if (length >= 0) {
                    target[length] = '\0';
                    failed = text_add_string(&lines, " -> ") != 0 ||
                             text_add_shown(&lines, target) != 0;
                }
            }
        }
        failed = failed != 0 || text_add_string(&lines, "\n") != 0 ||
                 (i > 0 && text_add_string(&names, "/") != 0) ||
                 text_add_string(&names, entry->name) != 0 ||
                 text_add(&marks, mark, 1) != 0;
    }
    if (failed != 0) {
        set_reason(path, "out of memory");
    } else if (names.length > LAYOUT_MAX_BYTES) {
        set_reason(path, "the names are too long to show");
        failed = 1;
    }
    if (failed == 0) {
        failed = out_chunks(call, 5, &lines) != 0 ||
                 macro_out_string(call, 6,
                                  names.data != NULL ? names.data : "") != 0 ||
                 macro_out_string(call, 7,
                                  marks.data != NULL ? marks.data : "") != 0 ||
                 macro_out_int(call, 8, conv_i64(2 + 10 + 1 + owner_width + 1 +
                               size_width + 1 + 16 + 1 + 1)) != 0;
        if (failed != 0) {
            text_free(&lines);
            text_free(&names);
            text_free(&marks);
            free(entries);

            return 1;
        }
    }
    text_free(&lines);
    text_free(&names);
    text_free(&marks);
    free(entries);
    if (failed != 0) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, conv_i64(count));
}


/*
 * dir_pick (names, marks, kind, out list picked): the names of the entries
 * which have the mark "kind" (one character) in the marks.  "names" is the
 * names joined with slashes and "marks" has one character for each of them,
 * as dir_layout gives them.  Returns how many.
 */
static int
prim_dir_pick(struct macro_call *call)
{
    const char *names = macro_arg_string(call, 0);
    const char *marks = macro_arg_string(call, 1);
    const char *kind = macro_arg_string(call, 2);
    struct macro_value list;
    size_t index = 0;
    size_t count = 0;
    const char *at = names;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    while (marks[index] != '\0' && kind[0] != '\0') {
        size_t span = strcspn(at, "/");

        if (marks[index] == kind[0]) {
            struct macro_value item;
            char name[NAME_MAX + 2];
            size_t length = span < sizeof name - 1 ? span : sizeof name - 1;

            memcpy(name, at, length);
            name[length] = '\0';
            memset(&item, 0, sizeof item);
            if (macro_value_set_string(&item, name) != 0 ||
                macro_list_append(list.list, &item) != 0) {
                macro_value_clear(&item);
                macro_value_clear(&list);

                return macro_fail(call, "Out of memory.");
            }
            macro_value_clear(&item);
            count++;
        }
        if (at[span] == '\0') {
            break;
        }
        at += span + 1;
        index++;
    }
    rc = macro_out_value(call, 3, &list);
    macro_value_clear(&list);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(count));
}


/*
 * dir_mark_match (pattern, names, marks, out new_marks): the marks with a star
 * (*) for every entry whose name matches the pattern as dir_match says; a
 * mark which is not a blank stays.  Returns how many names match.
 */
static int
prim_dir_mark_match(struct macro_call *call)
{
    const char *pattern = macro_arg_string(call, 0);
    const char *names = macro_arg_string(call, 1);
    const char *marks = macro_arg_string(call, 2);
    size_t length = strlen(marks);
    char *result = malloc(length + 1);
    size_t index = 0;
    size_t count = 0;
    const char *at = names;

    if (result == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    memcpy(result, marks, length + 1);
    while (index < length) {
        size_t span = strcspn(at, "/");
        char name[NAME_MAX + 2];
        size_t size = span < sizeof name - 1 ? span : sizeof name - 1;

        memcpy(name, at, size);
        name[size] = '\0';
        if (strcmp(name, "..") != 0 && name_matches(pattern, name) != 0) {
            count++;
            if (result[index] == ' ') {
                result[index] = '*';
            }
        }
        if (at[span] == '\0') {
            break;
        }
        at += span + 1;
        index++;
    }
    if (macro_out_string(call, 3, result) != 0) {
        free(result);

        return 1;
    }
    free(result);

    return macro_return_int(call, conv_i64(count));
}


/*
 * file_stat (path, out list fields): the fields of the file, a link not
 * followed: the name (the last part of the path), the size in bytes, the
 * mode (ten characters), the owner, the time, the type letter, the target of
 * a symbolic link (empty for another file) and the type letter of what the
 * path leads to after following links (a question mark when it leads
 * nowhere).  Returns 1, or 0 with the reason kept.
 */
static int
prim_file_stat(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    struct stat info;
    struct entry entry;
    char name[NAME_MAX + 1];
    char size[32];
    char mode[TEXT_SIZE];
    char owner[TEXT_SIZE];
    char when[TEXT_SIZE];
    char type[2];
    char target[PATH_MAX];
    char leads[2];
    const char *fields[8];
    ssize_t length;
    struct stat followed;

    clear_error();
    if (path[0] == '\0') {
        set_reason("(empty)", "there is no file name");

        return macro_return_int(call, 0);
    }
    memset(&entry, 0, sizeof entry);
    leads[0] = '?';
    if (remote_is_name(path) != 0) {
        struct dircache_entry found;
        char reason[512];

        if (dircache_stat(path, &found, reason, sizeof reason) == 2) {
            set_trimmed(path, reason);

            return macro_return_int(call, 0);
        }
        take_remote(&entry, &found);
        base_name(path, name, sizeof name);
        snprintf(target, sizeof target, "%s", entry.target);
        leads[0] = entry.type == 'l' ? found.followed : entry.type;
    } else if (ops->lstat(path, &info) != 0) {
        set_error(path, errno);

        return macro_return_int(call, 0);
    } else {
        entry.known = 1;
        entry.type = type_letter(info.st_mode);
        entry.mode = info.st_mode;
        entry.user = info.st_uid;
        entry.size = info.st_size;
        entry.modified = info.st_mtime;
        base_name(path, name, sizeof name);
    }
    column_text(&entry, 3, size, sizeof size);
    column_text(&entry, 1, mode, sizeof mode);
    column_text(&entry, 2, owner, sizeof owner);
    column_text(&entry, 4, when, sizeof when);
    type[0] = entry.type;
    type[1] = '\0';
    leads[1] = '\0';
    if (entry.remote == 0) {
        target[0] = '\0';
        leads[0] = entry.type;
    }
    if (entry.type == 'l' && entry.remote == 0) {
        length = ops->readlink(path, target, sizeof target - 1);
        if (length < 0) {
            length = 0;
        }
        target[length] = '\0';
        leads[0] = ops->stat(path, &followed) == 0 ?
                   type_letter(followed.st_mode) : '?';
    }
    fields[0] = name;
    fields[1] = size;
    fields[2] = mode;
    fields[3] = owner;
    fields[4] = when;
    fields[5] = type;
    fields[6] = target;
    fields[7] = leads;
    if (out_strings(call, 1, fields, 8) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/*
 * dir_absolute (path): the whole name of a path, made with the working
 * directory when it is not absolute, with "." and ".." parts, empty parts
 * and a trailing slash taken out by the text alone (links are not looked
 * at).  ".." at the root stays at the root.  Gives "" and keeps a reason if
 * the working directory cannot be found or the name is too long.
 */
static int
prim_dir_absolute(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    char whole[PATH_MAX * 2];
    char result[PATH_MAX * 2];
    char expanded[PATH_MAX];
    size_t used = 0;
    char *part;
    char *save = NULL;
    size_t prefix = remdir_prefix(path);

    clear_error();

    /* A tilde of a remote path is the home directory on the other end. */
    if (prefix != 0 && path[prefix] == '~') {
        char reason[512];

        if (remdir_expand(path, expanded, sizeof expanded, reason,
                          sizeof reason) != 0) {
            set_trimmed(path, reason);

            return macro_return_string(call, "");
        }
        path = expanded;
        prefix = remdir_prefix(path);
    }
    if (prefix != 0 && path[prefix] == '/') {
        snprintf(whole, sizeof whole, "%s", path + prefix);
    } else if (prefix != 0) {
        set_reason(path, "the remote path is not absolute");

        return macro_return_string(call, "");
    } else if (path[0] == '/') {
        snprintf(whole, sizeof whole, "%s", path);
    } else {
        char directory[PATH_MAX];

        if (getcwd(directory, sizeof directory) == NULL) {
            set_error("(working directory)", errno);

            return macro_return_string(call, "");
        }
        snprintf(whole, sizeof whole, "%s/%s", directory, path);
    }
    result[0] = '\0';
    for (part = strtok_r(whole, "/", &save); part != NULL;
         part = strtok_r(NULL, "/", &save)) {
        size_t length = strlen(part);

        if (strcmp(part, ".") == 0) {
            continue;
        }
        if (strcmp(part, "..") == 0) {
            while (used > 0 && result[used - 1] != '/') {
                used--;
            }
            if (used > 0) {
                used--;
            }
            result[used] = '\0';
            continue;
        }
        if (used + length + 2 > sizeof result) {
            set_reason(path, "the name is too long");

            return macro_return_string(call, "");
        }
        result[used] = '/';
        memcpy(result + used + 1, part, length + 1);
        used += length + 1;
    }
    if (used == 0) {
        snprintf(result, sizeof result, "/");
    }
    if (prefix != 0) {
        char joined[PATH_MAX * 3];

        snprintf(joined, sizeof joined, "%.*s%s", conv_int(conv_i64(prefix)),
                 path, result);

        return macro_return_string(call, joined);
    }

    return macro_return_string(call, result);
}


/*
 * dir_match (pattern, name): 1 if the name matches the pattern.  A pattern
 * with one of the characters * ? [ is a shell pattern for the whole name
 * (case matters); a pattern without them matches a name which contains it.
 * An empty pattern matches every name.
 */
static int
prim_dir_match(struct macro_call *call)
{
    const char *pattern = macro_arg_string(call, 0);
    const char *name = macro_arg_string(call, 1);

    if (pattern[0] == '\0') {
        return macro_return_int(call, 1);
    }
    if (strpbrk(pattern, "*?[") == NULL) {
        return macro_return_int(call, strstr(name, pattern) != NULL);
    }

    return macro_return_int(call, fnmatch(pattern, name, 0) == 0);
}


/* inq_dir_error (out text): the reason of the last failure of a primitive of
 * this file, or "".  Returns 1 if there is one, else 0. */
static int
prim_inq_dir_error(struct macro_call *call)
{
    if (macro_out_string(call, 0, error_text) != 0) {
        return 1;
    }

    return macro_return_int(call, error_text[0] != '\0');
}


/* A copy of a path without the slashes at its end (the root stays "/"), so
 * that a symbolic link with a slash after it is still the link. */
static void
trim_slashes(const char *path, char *out, size_t size)
{
    size_t length = strlen(path);

    while (length > 1 && path[length - 1] == '/') {
        length--;
    }
    if (length >= size) {
        length = size - 1;
    }
    memcpy(out, path, length);
    out[length] = '\0';
}


/* Whether the path names the root or a name which must not be deleted: it
 * is empty, it is made of slashes only, or its last part is "." or "..". */
static int
refused_name(const char *path)
{
    char name[NAME_MAX + 2];

    if (path[0] == '\0') {
        return 1;
    }
    base_name(path, name, sizeof name);

    return strcmp(name, "/") == 0 || strcmp(name, ".") == 0 ||
           strcmp(name, "..") == 0 || name[0] == '\0';
}


/* Deleting. */

/* A list of names read from a directory, from malloc. */
struct names {
    char **item;
    size_t count;
    size_t capacity;
};


static void
names_free(struct names *names)
{
    size_t i;

    for (i = 0; i < names->count; i++) {
        free(names->item[i]);
    }
    free(names->item);
    names->item = NULL;
    names->count = 0;
    names->capacity = 0;
}


/* Read the names of a directory (not "." and ".."), so that the directory can
 * change while they are used.  Returns nonzero with the reason kept. */
static int
names_read(const char *path, struct names *names)
{
    DIR *dir = ops->opendir(path);
    struct dirent *item;

    memset(names, 0, sizeof *names);
    if (dir == NULL) {
        set_error(path, errno);

        return 1;
    }
    for (;;) {
        char *copy;

        errno = 0;
        item = ops->readdir(dir);
        if (item == NULL) {
            if (errno != 0) {
                set_error(path, errno);
                ops->closedir(dir);
                names_free(names);

                return 1;
            }
            break;
        }
        if (strcmp(item->d_name, ".") == 0 ||
            strcmp(item->d_name, "..") == 0) {
            continue;
        }
        if (names->count == names->capacity) {
            size_t more = names->capacity == 0 ? 32 : names->capacity * 2;
            char **bigger = realloc(names->item, more * sizeof *bigger);

            if (bigger == NULL) {
                set_reason(path, "out of memory");
                ops->closedir(dir);
                names_free(names);

                return 1;
            }
            names->item = bigger;
            names->capacity = more;
        }
        copy = strdup(item->d_name);
        if (copy == NULL) {
            set_reason(path, "out of memory");
            ops->closedir(dir);
            names_free(names);

            return 1;
        }
        names->item[names->count] = copy;
        names->count++;
    }
    ops->closedir(dir);

    return 0;
}


/* Delete a file, or a directory with all that is in it.  A link is removed
 * as a link.  Returns nonzero with the reason kept. */
static int
delete_tree(const char *path, int depth)
{
    struct stat info;
    struct names names;
    size_t i;

    if (ops->lstat(path, &info) != 0) {
        set_error(path, errno);

        return 1;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        if (ops->unlink(path) != 0) {
            set_error(path, errno);

            return 1;
        }

        return 0;
    }
    if (depth >= MAX_DEPTH) {
        set_reason(path, "the tree is too deep");

        return 1;
    }
    if (names_read(path, &names) != 0) {
        return 1;
    }
    for (i = 0; i < names.count; i++) {
        char child[PATH_MAX];

        if (join(child, sizeof child, path, names.item[i]) != 0) {
            set_reason(path, "the name is too long");
            names_free(&names);

            return 1;
        }
        if (delete_tree(child, depth + 1) != 0) {
            names_free(&names);

            return 1;
        }
    }
    names_free(&names);
    if (ops->rmdir(path) != 0) {
        set_error(path, errno);

        return 1;
    }

    return 0;
}


/*
 * delete_file (path, flags): delete a file, a symbolic link (the link, never
 * what it points to) or an empty directory; flag 1 deletes a directory with
 * everything in it.  The root, an empty name and a name which ends in "." or
 * ".." are refused.  It asks nothing: the macro asks.  Returns 1, or 0 with
 * the reason kept.
 */
static int
prim_delete_file(struct macro_call *call)
{
    char path[PATH_MAX];
    int flags = small_arg(call, 1, 255);
    struct stat info;

    clear_error();
    trim_slashes(macro_arg_string(call, 0), path, sizeof path);
    if (refused_name(path) != 0) {
        set_reason(path, "refused: that name is never deleted");

        return macro_return_int(call, 0);
    }
    if (remote_is_name(path) != 0) {
        return macro_return_int(call, remote_change((flags &
                                DELETE_RECURSIVE) != 0 ? "delete-tree" :
                                "delete", path, NULL));
    }
    if (ops->lstat(path, &info) != 0) {
        set_error(path, errno);

        return macro_return_int(call, 0);
    }
    if (S_ISDIR(info.st_mode) != 0 && (flags & DELETE_RECURSIVE) == 0) {
        if (ops->rmdir(path) != 0) {
            set_error(path, errno);

            return macro_return_int(call, 0);
        }

        return macro_return_int(call, 1);
    }

    return macro_return_int(call, delete_tree(path, 0) == 0);
}


/* Copying. */

/* Copy the bytes of a regular file.  The new file is made with the mode 0600
 * and gets the mode of the old one at the end, so that a file which cannot be
 * written (mode 0444) is copied whole.  Returns nonzero with the reason
 * kept. */
static int
copy_regular(const char *from, const char *to, const struct stat *source,
             int flags)
{
    struct stat existing;
    char *block;
    int in;
    int out;
    int failed = 0;
    int open_flags = O_WRONLY | O_CREAT | O_EXCL;

    if (ops->lstat(to, &existing) == 0) {
        if ((flags & COPY_OVERWRITE) == 0) {
            set_reason(to, "the file exists");

            return 1;
        }
        if (existing.st_dev == source->st_dev &&
            existing.st_ino == source->st_ino) {
            set_reason(to, "the source and the target are the same file");

            return 1;
        }
        if (S_ISDIR(existing.st_mode) != 0) {
            set_reason(to, "the target is a directory");

            return 1;
        }

        /* A link or a file is replaced; a link is never written through. */
        if (ops->unlink(to) != 0) {
            set_error(to, errno);

            return 1;
        }
    }
    in = ops->open(from, O_RDONLY, 0);
    if (in < 0) {
        set_error(from, errno);

        return 1;
    }
    out = ops->open(to, open_flags, 0600);
    if (out < 0) {
        set_error(to, errno);
        ops->close(in);

        return 1;
    }
    block = malloc(COPY_BLOCK);
    if (block == NULL) {
        set_reason(to, "out of memory");
        ops->close(in);
        ops->close(out);
        ops->unlink(to);

        return 1;
    }
    for (;;) {
        ssize_t got = ops->read(in, block, COPY_BLOCK);
        ssize_t sent = 0;

        if (got < 0) {
            set_error(from, errno);
            failed = 1;
            break;
        }
        if (got == 0) {
            break;
        }
        while (sent < got) {
            ssize_t more = ops->write(out, block + sent, conv_size(got - sent));

            if (more <= 0) {
                set_error(to, more < 0 ? errno : ENOSPC);
                failed = 1;
                break;
            }
            sent += more;
        }
        if (failed != 0) {
            break;
        }
    }
    free(block);
    ops->close(in);
    if (ops->close(out) != 0 && failed == 0) {
        set_error(to, errno);
        failed = 1;
    }
    if (failed == 0 && ops->chmod(to, source->st_mode & 07777) != 0) {
        set_error(to, errno);
        failed = 1;
    }
    if (failed != 0) {
        ops->unlink(to);
    }

    return failed;
}


/* Copy a symbolic link as a link. */
static int
copy_link(const char *from, const char *to, int flags)
{
    struct stat existing;
    char target[PATH_MAX];
    ssize_t length;

    if (ops->lstat(to, &existing) == 0) {
        if ((flags & COPY_OVERWRITE) == 0 || S_ISDIR(existing.st_mode) != 0) {
            set_reason(to, "the file exists");

            return 1;
        }
        if (ops->unlink(to) != 0) {
            set_error(to, errno);

            return 1;
        }
    }
    length = ops->readlink(from, target, sizeof target - 1);
    if (length < 0) {
        set_error(from, errno);

        return 1;
    }
    target[length] = '\0';
    if (ops->symlink(target, to) != 0) {
        set_error(to, errno);

        return 1;
    }

    return 0;
}


static int
copy_tree(const char *from, const char *to, int flags, int depth,
          const struct stat *inside);


/* Copy a directory with what is in it.  "inside" is the new top directory
 * when the copy is made below the first level, so that a tree which is copied
 * into itself does not copy the copy. */
static int
copy_directory(const char *from, const char *to, const struct stat *source,
               int flags, int depth, const struct stat *inside)
{
    struct stat existing;
    struct stat made;
    struct names names;
    size_t i;
    int created = 0;
    int failed = 0;

    if ((flags & COPY_RECURSIVE) == 0) {
        set_reason(from, "is a directory");

        return 1;
    }
    if (depth >= MAX_DEPTH) {
        set_reason(from, "the tree is too deep");

        return 1;
    }
    if (ops->lstat(to, &existing) == 0) {
        if ((flags & COPY_OVERWRITE) == 0 || S_ISDIR(existing.st_mode) == 0) {
            set_reason(to, "the file exists");

            return 1;
        }
    } else {
        if (ops->mkdir(to, 0700) != 0) {
            set_error(to, errno);

            return 1;
        }
        created = 1;
    }
    if (ops->lstat(to, &made) != 0) {
        set_error(to, errno);

        return 1;
    }
    if (inside == NULL) {
        inside = &made;
    }
    memset(&names, 0, sizeof names);
    failed = names_read(from, &names);
    for (i = 0; i < names.count && failed == 0; i++) {
        char child_from[PATH_MAX];
        char child_to[PATH_MAX];
        struct stat child;

        if (join(child_from, sizeof child_from, from, names.item[i]) != 0 ||
            join(child_to, sizeof child_to, to, names.item[i]) != 0) {
            set_reason(from, "the name is too long");
            failed = 1;
            break;
        }
        if (ops->lstat(child_from, &child) == 0 &&
            child.st_dev == inside->st_dev &&
            child.st_ino == inside->st_ino) {
            continue;
        }
        failed = copy_tree(child_from, child_to, flags, depth + 1, inside);
    }
    names_free(&names);
    if (failed == 0 && created != 0 &&
        ops->chmod(to, source->st_mode & 07777) != 0) {
        set_error(to, errno);
        failed = 1;
    }
    if (failed != 0 && created != 0) {
        /* What was made is taken away again, and the reason stays. */
        char reason[TEXT_SIZE];

        snprintf(reason, sizeof reason, "%s", error_text);
        delete_tree(to, 0);
        snprintf(error_text, sizeof error_text, "%s", reason);
    }

    return failed;
}


/* Copy a file, a link or a tree.  Returns nonzero with the reason kept. */
static int
copy_tree(const char *from, const char *to, int flags, int depth,
          const struct stat *inside)
{
    struct stat source;

    if (ops->lstat(from, &source) != 0) {
        set_error(from, errno);

        return 1;
    }
    if (S_ISLNK(source.st_mode) != 0) {
        return copy_link(from, to, flags);
    }
    if (S_ISDIR(source.st_mode) != 0) {
        return copy_directory(from, to, &source, flags, depth, inside);
    }
    if (S_ISREG(source.st_mode) != 0) {
        return copy_regular(from, to, &source, flags);
    }
    set_reason(from, "is not a regular file, a directory or a link");

    return 1;
}


/*
 * copy_file (from, to, flags): copy a file, a symbolic link (as a link) or,
 * with flag 2, a directory with everything in it (links in it are copied as
 * links, never followed).  A target which exists is an error unless flag 1
 * (overwrite) is given.  "to" is the new name, not a directory to copy into.
 * Returns 1, or 0 with the reason kept; a tree stops at its first failure.
 */
static int
prim_copy_file(struct macro_call *call)
{
    char from[PATH_MAX];
    char to[PATH_MAX];
    int flags = small_arg(call, 2, 255);

    clear_error();
    trim_slashes(macro_arg_string(call, 0), from, sizeof from);
    trim_slashes(macro_arg_string(call, 1), to, sizeof to);
    if (from[0] == '\0' || to[0] == '\0') {
        set_reason("(empty)", "there is no file name");

        return macro_return_int(call, 0);
    }
    if (remote_is_name(from) != 0 || remote_is_name(to) != 0) {
        return macro_return_int(call, remote_change("copy", from, to));
    }

    return macro_return_int(call, copy_tree(from, to, flags, 0, NULL) == 0);
}


/*
 * rename_file (from, to): rename or move a file or directory.  A target which
 * exists is an error (nothing is replaced).  Between two file systems the
 * tree is copied and then deleted.  Returns 1, or 0 with the reason kept.
 */
static int
prim_rename_file(struct macro_call *call)
{
    char from[PATH_MAX];
    char to[PATH_MAX];
    struct stat info;

    clear_error();
    trim_slashes(macro_arg_string(call, 0), from, sizeof from);
    trim_slashes(macro_arg_string(call, 1), to, sizeof to);
    if (from[0] == '\0' || to[0] == '\0') {
        set_reason("(empty)", "there is no file name");

        return macro_return_int(call, 0);
    }
    if (refused_name(from) != 0) {
        set_reason(from, "refused: that name is never moved");

        return macro_return_int(call, 0);
    }
    if (remote_is_name(from) != 0 || remote_is_name(to) != 0) {
        return macro_return_int(call, remote_change("rename", from, to));
    }
    if (ops->lstat(from, &info) != 0) {
        set_error(from, errno);

        return macro_return_int(call, 0);
    }
    if (ops->lstat(to, &info) == 0) {
        set_reason(to, "the file exists");

        return macro_return_int(call, 0);
    }
    if (ops->rename(from, to) == 0) {
        return macro_return_int(call, 1);
    }
    if (errno != EXDEV) {
        set_error(from, errno);

        return macro_return_int(call, 0);
    }
    if (copy_tree(from, to, COPY_RECURSIVE, 0, NULL) != 0) {
        char reason[TEXT_SIZE];

        snprintf(reason, sizeof reason, "%s", error_text);
        delete_tree(to, 0);
        snprintf(error_text, sizeof error_text, "%s", reason);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, delete_tree(from, 0) == 0);
}


/*
 * make_directory (path, parents): make a directory with the mode 0777 less
 * the umask.  With parents not 0 the missing directories on the way are made
 * as well, and one which exists is no error.  Returns 1, or 0 with the reason
 * kept.
 */
static int
prim_make_directory(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    int parents = macro_arg_int(call, 1) != 0;
    char copy[PATH_MAX];
    struct stat info;
    size_t i;

    clear_error();
    if (path[0] == '\0') {
        set_reason("(empty)", "there is no directory name");

        return macro_return_int(call, 0);
    }
    if (strlen(path) >= sizeof copy) {
        set_reason(path, "the name is too long");

        return macro_return_int(call, 0);
    }
    if (remote_is_name(path) != 0) {
        return macro_return_int(call, remote_change("mkdir", path, NULL));
    }
    snprintf(copy, sizeof copy, "%s", path);
    if (parents != 0) {
        for (i = 1; copy[i] != '\0'; i++) {
            if (copy[i] == '/' && copy[i - 1] != '/') {
                copy[i] = '\0';
                if (ops->mkdir(copy, 0777) != 0 && errno != EEXIST) {
                    set_error(copy, errno);

                    return macro_return_int(call, 0);
                }
                copy[i] = '/';
            }
        }
    }
    if (ops->mkdir(copy, 0777) != 0) {
        int number = errno;

        if (number == EEXIST && parents != 0 &&
            ops->stat(copy, &info) == 0 && S_ISDIR(info.st_mode) != 0) {
            return macro_return_int(call, 1);
        }
        set_error(path, number);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* chmod_file (path, mode): set the permission bits (0 to 07777; write octal
 * numbers with a leading 0 in the language).  Returns 1, or 0 with the reason
 * kept. */
static int
prim_chmod_file(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    int64_t mode = macro_arg_int(call, 1);

    clear_error();
    if (mode < 0 || mode > 07777) {
        set_reason(path, "the mode must be from 0 to 07777");

        return macro_return_int(call, 0);
    }
    if (remote_is_name(path) != 0) {
        char octal[16];

        snprintf(octal, sizeof octal, "%o", conv_uint(mode & 07777));

        return macro_return_int(call, remote_change("chmod", path, octal));
    }
    if (ops->chmod(path, mode & 07777) != 0) {
        set_error(path, errno);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* The key map of the current buffer. */

int
macro_dir_buffer_map(const struct macro_editor *editor)
{
    if (editor->buffers == NULL || editor->buffers->active == NULL) {
        return 0;
    }

    return editor->buffers->active->keymap;
}


/* set_buffer_keyboard (map): the keys of the current buffer are looked up in
 * this map, before the global map and after the maps of the stack (0 takes
 * the map away).  Returns the old map.  A map which does not exist is an
 * error. */
static int
prim_set_buffer_keyboard(struct macro_call *call)
{
    struct macro_editor *ed = macro_call_user(call);
    int64_t map = macro_arg_int(call, 0);
    int old;

    if (ed->buffers == NULL || ed->buffers->active == NULL) {
        return macro_return_int(call, 0);
    }
    if (map != 0 && (ed->keys == NULL || map < 0 || map > INT_MAX ||
                     keytable_check_id(&ed->keys->table,
                                       map & INT_MAX) == 0)) {
        return macro_fail(call, "set_buffer_keyboard: there is no such "
                          "keyboard");
    }
    old = ed->buffers->active->keymap;
    ed->buffers->active->keymap = map & INT_MAX;

    return macro_return_int(call, old);
}


/* inq_buffer_keyboard (): the map of the current buffer, 0 if none. */
static int
prim_inq_buffer_keyboard(struct macro_call *call)
{
    return macro_return_int(call, macro_dir_buffer_map(macro_call_user(call)));
}


/*
 * dircache_put (path, text): keep the listing of a directory which a macro
 * has read (see src/dircache.h for the form of the text).  Returns 1, or 0
 * with the reason kept.
 */
static int
prim_dircache_put(struct macro_call *call)
{
    char message[512];

    clear_error();
    if (dircache_put(macro_arg_string(call, 0), macro_arg_string(call, 1),
                     message, sizeof message) != 0) {
        set_trimmed(macro_arg_string(call, 0), message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* dircache_forget (path): forget a directory.  An empty path forgets all. */
static int
prim_dircache_forget(struct macro_call *call)
{
    if (macro_arg_string(call, 0)[0] == '\0') {
        dircache_forget_all();
    } else {
        dircache_forget(macro_arg_string(call, 0));
    }

    return macro_return_int(call, 1);
}


/* dircache_has (path): 1 when the listing of the directory is kept. */
static int
prim_dircache_has(struct macro_call *call)
{
    return macro_return_int(call, dircache_get(macro_arg_string(call, 0)) !=
                            NULL);
}


/* The command which a call which finds a directory missing asks for. */
static char want_module[64];
static char want_command[128];


void
macro_dir_want(void *context, const char *directory)
{
    struct macro_core *core = context;

    if (core != NULL && want_command[0] != '\0') {
        macro_core_queue_values(core, want_module[0] != '\0' ?
                                want_module : NULL, want_command, "s",
                                directory);
    }
}


void
macro_dir_unwant(void)
{
    want_module[0] = '\0';
    want_command[0] = '\0';
}


/*
 * dircache_want (command): the macro command which is queued, with the whole
 * name of a directory as its argument, when the completion of a name finds
 * the directory missing in the cache.  An empty command takes it away.
 */
static int
prim_dircache_want(struct macro_call *call)
{
    const char *module = macro_core_module(call);
    const char *command = macro_arg_string(call, 0);

    if (strlen(command) >= sizeof want_command ||
        (module != NULL && strlen(module) >= sizeof want_module)) {
        return macro_fail(call, "dircache_want: the command is too long");
    }
    snprintf(want_module, sizeof want_module, "%s", module != NULL ?
             module : "");
    snprintf(want_command, sizeof want_command, "%s", command);

    return macro_return_int(call, 1);
}


/*
 * dircache_miss (directory): a completion found the directory missing in the
 * cache.  The command of dircache_want is queued with the name, and the
 * prompt which waits is told when a directory has been given.  Returns 1.
 */
static int
prim_dircache_miss(struct macro_call *call)
{
    dircache_miss(macro_arg_string(call, 0));

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "dircache_put", "ss", prim_dircache_put },
    { "dircache_miss", "s", prim_dircache_miss },
    { "dircache_forget", "s", prim_dircache_forget },
    { "dircache_has", "s", prim_dircache_has },
    { "dircache_want", "s", prim_dircache_want },
    { "dir_list", "sLLLLLi", prim_dir_list },
    { "dir_names", "sLi", prim_dir_names },
    { "file_stat", "sL", prim_file_stat },
    { "dir_absolute", "s", prim_dir_absolute },
    { "dir_match", "ss", prim_dir_match },
    { "dir_layout", "sisssLSSI", prim_dir_layout },
    { "dir_pick", "sssL", prim_dir_pick },
    { "dir_mark_match", "sssS", prim_dir_mark_match },
    { "inq_dir_error", "S", prim_inq_dir_error },
    { "rename_file", "ss", prim_rename_file },
    { "copy_file", "ssi", prim_copy_file },
    { "make_directory", "si", prim_make_directory },
    { "delete_file", "si", prim_delete_file },
    { "chmod_file", "si", prim_chmod_file },
    { "set_buffer_keyboard", "i", prim_set_buffer_keyboard },
    { "inq_buffer_keyboard", "", prim_inq_buffer_keyboard }
};


int
macro_dir_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
