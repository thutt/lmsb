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

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "files.h"
#include "conv.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LINK_LIMIT 40
#define TEMP_BASE_LIMIT 100

static const struct file_ops real_ops = {
    write, fsync, close, rename, link
};

static const struct file_ops *ops = &real_ops;

static file_backend_select backend_select = NULL;
static void *backend_select_context = NULL;
static file_backend_select macro_select = NULL;
static void *macro_select_context = NULL;


void
file_set_backend_hook(file_backend_select select, void *context)
{
    backend_select = select;
    backend_select_context = context;
}


void
file_set_macro_backend_hook(file_backend_select select, void *context)
{
    macro_select = select;
    macro_select_context = context;
}


/* The back end for a name, or NULL for the local code.  "context" gets the
 * context of the hook which found the back end. */
static const struct file_backend *
backend_for(const char *path, void **context)
{
    const struct file_backend *backend;

    if (macro_select != NULL) {
        backend = macro_select(macro_select_context, path);
        if (backend != NULL) {
            *context = macro_select_context;

            return backend;
        }
    }
    *context = backend_select_context;
    if (backend_select == NULL) {
        return NULL;
    }

    return backend_select(backend_select_context, path);
}


/* Put the file back on the local code. */
static void
use_local(struct file *file)
{
    file->backend = NULL;
    file->backend_context = NULL;
}


void
file_set_ops(const struct file_ops *table)
{
    ops = table != NULL ? table : &real_ops;
}


const struct file_ops *
file_real_ops(void)
{
    return &real_ops;
}


void
file_init(struct file *file, struct buffer *buffer)
{
    memset(file, 0, sizeof *file);
    file->buffer = buffer;
    file->backup = FILE_BACKUP_ONCE;
}


void
file_release(struct file *file)
{
    free(file->path);
    file->path = NULL;
    free(file->requested);
    file->requested = NULL;
}


int
file_set_backup(struct file *file, int on)
{
    int old = file->backup;

    if (on < FILE_BACKUP_NONE || on > FILE_BACKUP_NUMBERED) {
        on = FILE_BACKUP_ONCE;
    }
    file->backup = on;

    return old;
}


int
file_is_modified(const struct file *file)
{
    return buffer_modified(file->buffer) != 0;
}


size_t
files_modified_count(const struct file *files, size_t count)
{
    size_t modified = 0;
    size_t i;

    for (i = 0; i < count; i++) {
        if (file_is_modified(&files[i]) != 0) {
            modified++;
        }
    }

    return modified;
}


/* The directory of the backups; empty for the directory of the file. */
static char backup_directory[PATH_MAX];

/* How many numbered backups of a file stay. */
static unsigned long backup_keep = FILE_BACKUP_KEEP;


void
file_set_backup_dir(const char *directory)
{
    snprintf(backup_directory, sizeof backup_directory, "%s",
             directory != NULL ? directory : "");
}


void
file_set_backup_keep(long keep)
{
    if (keep < 1) {
        keep = 1;
    }
    if (keep > FILE_BACKUP_SCAN) {
        keep = FILE_BACKUP_SCAN;
    }
    backup_keep = conv_size(keep);
}


long
file_backup_keep(void)
{
    return conv_i64(backup_keep);
}


const char *
file_backup_dir(void)
{
    return backup_directory;
}


/* A number for a text, FNV-1a, which tells the real paths apart. */
static uint64_t
path_hash(const char *text)
{
    uint64_t hash = 14695981039346656037u;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        hash ^= conv_uchar(text[i]);
        hash *= 1099511628211u;
    }

    return hash;
}


int
file_backup_name(const char *target, char *name, size_t size)
{
    char real[PATH_MAX];
    const char *base;
    int length;
    size_t used;

    if (backup_directory[0] == '\0') {
        length = snprintf(name, size, "%s.bak", target);
        used = conv_size(length);

        return length < 0 || used >= size;
    }

    /* In the directory of the backups the name is the name of the file, cut
     * to a sane length, a number made of its real path, and ".bak", so that
     * two files of the same name in different directories have two backups. */
    if (realpath(target, real) == NULL) {
        snprintf(real, sizeof real, "%s", target);
    }
    base = strrchr(real, '/');
    base = base != NULL ? base + 1 : real;
    length = snprintf(name, size, "%s/%.120s.%016" PRIx64 ".bak",
                      backup_directory, base, path_hash(real));
    used = conv_size(length);

    return length < 0 || used >= size;
}


/* Write "path: text" for an error number into the message. */
static void
say_errno(char *message, size_t size, const char *path, int number)
{
    snprintf(message, size, "%s: %s", path, strerror(number));
}


static void
say(char *message, size_t size, const char *path, const char *text)
{
    snprintf(message, size, "%s: %s", path, text);
}


static void
identity_of(const struct stat *info, struct file_identity *identity)
{
    identity->exists = 1;
    identity->device = info->st_dev;
    identity->inode = info->st_ino;
    identity->size = info->st_size;
    identity->modified = info->st_mtim;
}


static int
identity_same(const struct file_identity *a, const struct file_identity *b)
{
    if (a->exists == 0 || b->exists == 0) {
        return a->exists == b->exists;
    }

    return a->device == b->device && a->inode == b->inode &&
        a->size == b->size && a->modified.tv_sec == b->modified.tv_sec &&
        a->modified.tv_nsec == b->modified.tv_nsec;
}


/* The identity of what is on the disk at the path (a link is followed).
 * Returns zero, or the error number if it cannot be told. */
static int
disk_identity(const char *path, struct file_identity *identity,
              struct stat *info)
{
    memset(identity, 0, sizeof *identity);
    if (stat(path, info) != 0) {
        return errno == ENOENT ? 0 : errno;
    }
    identity_of(info, identity);

    return 0;
}


enum files_status
file_check_disk(const struct file *file, char *message, size_t size)
{
    struct file_identity now;
    struct stat info;
    int number;

    message[0] = '\0';
    if (file->path == NULL) {
        snprintf(message, size, "There is no file name.");

        return FILES_NO_PATH;
    }
    if (file->backend != NULL) {
        if (file->backend->check != NULL) {
            return file->backend->check(file->backend_context, file, message,
                                        size);
        }

        return FILES_OK;
    }
    number = disk_identity(file->path, &now, &info);
    if (number != 0) {
        say_errno(message, size, file->path, number);

        return FILES_ERROR;
    }
    if (identity_same(&now, &file->identity) == 0) {
        say(message, size, file->path,
            "the file was changed on the disk after it was read");

        return FILES_CHANGED;
    }

    return FILES_OK;
}


static char *
copy_text(const char *text)
{
    size_t length = strlen(text) + 1;
    char *copy = malloc(length);

    if (copy != NULL) {
        memcpy(copy, text, length);
    }

    return copy;
}


/* Keep a new path in the file; returns nonzero if memory is short. */
static int
keep_path(struct file *file, const char *path)
{
    char *copy = copy_text(path);

    if (copy == NULL) {
        return 1;
    }
    free(file->path);
    file->path = copy;

    return 0;
}


enum files_status
file_open(struct file *file, const char *path, char *message, size_t size)
{
    struct stat info;
    struct file_identity identity;
    const struct file_backend *backend;
    void *backend_context = NULL;
    int fd;
    int number;

    message[0] = '\0';
    if (path[0] == '\0') {
        snprintf(message, size, "The file name is empty.");

        return FILES_ERROR;
    }
    backend = backend_for(path, &backend_context);
    if (backend != NULL) {
        return backend->open(backend_context, file, path, message, size);
    }
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0 && errno == ENOENT) {
        if (buffer_load_bytes(file->buffer, "", 0) != 0 ||
            keep_path(file, path) != 0) {
            say(message, size, path, "out of memory");

            return FILES_ERROR;
        }
        memset(&file->identity, 0, sizeof file->identity);
        file->saved_once = 0;
        use_local(file);
        buffer_set_read_only(file->buffer, 0);
        say(message, size, path, "new file");

        return FILES_NEW;
    }
    if (fd < 0) {
        say_errno(message, size, path, errno);

        return FILES_ERROR;
    }
    if (fstat(fd, &info) != 0) {
        number = errno;
        close(fd);
        say_errno(message, size, path, number);

        return FILES_ERROR;
    }
    if (S_ISREG(info.st_mode) == 0) {
        close(fd);
        say(message, size, path,
            S_ISDIR(info.st_mode) != 0 ? "is a directory" :
            "not a regular file");

        return FILES_ERROR;
    }
    errno = 0;
    if (buffer_load_fd(file->buffer, fd) != 0) {
        number = errno;
        close(fd);
        if (number != 0) {
            say_errno(message, size, path, number);
        } else {
            say(message, size, path, "cannot read the file");
        }

        return FILES_ERROR;
    }
    close(fd);
    if (keep_path(file, path) != 0) {
        say(message, size, path, "out of memory");

        return FILES_ERROR;
    }
    memset(&identity, 0, sizeof identity);
    identity_of(&info, &identity);
    file->identity = identity;
    file->saved_once = 0;
    use_local(file);

    /* A file which the person cannot write is shown read only. */
    buffer_set_read_only(file->buffer, access(path, W_OK) != 0);

    return FILES_OK;
}


enum files_status
file_set_path(struct file *file, const char *path, char *message, size_t size)
{
    struct stat info;
    const struct file_backend *backend;
    void *backend_context = NULL;

    message[0] = '\0';
    if (path[0] == '\0') {
        snprintf(message, size, "The file name is empty.");

        return FILES_ERROR;
    }
    backend = backend_for(path, &backend_context);
    if (backend != NULL) {
        return backend->set_path(backend_context, file, path, message, size);
    }
    if (strlen(path) >= PATH_MAX) {
        say(message, size, path, "the name is too long");

        return FILES_ERROR;
    }
    if (stat(path, &info) == 0 && S_ISDIR(info.st_mode) != 0) {
        say(message, size, path, "is a directory");

        return FILES_ERROR;
    }
    if (keep_path(file, path) != 0) {
        say(message, size, path, "out of memory");

        return FILES_ERROR;
    }
    memset(&file->identity, 0, sizeof file->identity);
    file->saved_once = 0;
    use_local(file);

    return FILES_OK;
}


/*
 * Follow symbolic links: the result is the name of the file which a write
 * must replace (it may not exist yet).  Returns zero, or an error number.
 */
static int
resolve_target(const char *path, char *target, size_t size)
{
    char link_text[PATH_MAX];
    char next[PATH_MAX];
    struct stat info;
    int depth;

    if (strlen(path) >= size) {
        return ENAMETOOLONG;
    }
    strcpy(target, path);
    for (depth = 0; depth < LINK_LIMIT; depth++) {
        ssize_t length;
        char *slash;

        if (lstat(target, &info) != 0 || S_ISLNK(info.st_mode) == 0) {
            return 0;
        }
        length = readlink(target, link_text, sizeof link_text - 1);
        if (length < 0) {
            return errno;
        }
        link_text[length] = '\0';
        slash = strrchr(target, '/');
        if (link_text[0] == '/' || slash == NULL) {
            if (snprintf(next, sizeof next, "%s", link_text) >= PATH_MAX) {
                return ENAMETOOLONG;
            }
        } else {
            *slash = '\0';
            if (snprintf(next, sizeof next, "%s/%s", target, link_text) >=
                PATH_MAX) {
                return ENAMETOOLONG;
            }
        }
        if (strlen(next) >= size) {
            return ENAMETOOLONG;
        }
        strcpy(target, next);
    }

    return ELOOP;
}


/* The state of the bytes which go to the temporary file. */
struct writer {
    int fd;
    int number;
};


static int
write_sink(void *context, const char *bytes, size_t length)
{
    struct writer *writer = context;

    while (length > 0) {
        ssize_t done = ops->write(writer->fd, bytes, length);

        if (done < 0 && errno == EINTR) {
            continue;
        }
        if (done <= 0) {
            writer->number = done < 0 ? errno : ENOSPC;

            return 1;
        }
        bytes += done;
        length -= conv_size(done);
    }

    return 0;
}


/* Make the directory with all its parents (mode 0700).  Returns zero, or the
 * number of the error. */
static int
make_directories(const char *path)
{
    char copy[PATH_MAX];
    struct stat info;
    size_t i;

    if (strlen(path) >= sizeof copy) {
        return ENAMETOOLONG;
    }
    strcpy(copy, path);
    for (i = 1; copy[i] != '\0'; i++) {
        if (copy[i] == '/') {
            copy[i] = '\0';
            if (mkdir(copy, 0700) != 0 && errno != EEXIST) {
                return errno;
            }
            copy[i] = '/';
        }
    }
    if (mkdir(copy, 0700) != 0 && errno != EEXIST) {
        return errno;
    }
    if (stat(copy, &info) != 0) {
        return errno;
    }

    return S_ISDIR(info.st_mode) ? 0 : ENOTDIR;
}


/* Make the backup of the old file: a link, or a copy where a link fails. */
static int
make_backup_to(const char *target, const char *name, const struct stat *old)
{
    char block[8192];
    int from;
    int to;
    int number = 0;
    int failed = 0;

    if (backup_directory[0] != '\0') {
        number = make_directories(backup_directory);
        if (number != 0) {
            return number;
        }
    }
    if (ops->link(target, name) == 0) {
        return 0;
    }
    if (errno == EEXIST) {
        if (unlink(name) != 0) {
            return errno;
        }
        if (ops->link(target, name) == 0) {
            return 0;
        }
    }
    from = open(target, O_RDONLY);
    if (from < 0) {
        return errno;
    }
    to = open(name, O_WRONLY | O_CREAT | O_TRUNC, old->st_mode & 0777);
    if (to < 0) {
        number = errno;
        close(from);

        return number;
    }
    for (;;) {
        ssize_t got = read(from, block, sizeof block);
        struct writer writer;

        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            number = errno;
            failed = 1;
            break;
        }
        if (got == 0) {
            break;
        }
        writer.fd = to;
        writer.number = 0;
        if (write_sink(&writer, block, conv_size(got)) != 0) {
            number = writer.number;
            failed = 1;
            break;
        }
    }
    close(from);
    if (failed == 0 && ops->close(to) != 0) {
        number = errno;
        failed = 1;
        to = -1;
    }
    if (failed != 0) {
        if (to >= 0) {
            close(to);
        }
        unlink(name);

        return number;
    }

    return 0;
}


/* The name of the backup with the number n of the numbered policy: the name
 * of the plain backup without its ".bak" and then ".~N~". */
static int
numbered_name(const char *target, unsigned long n, char *name, size_t size)
{
    char plain[PATH_MAX];
    size_t length;
    int written;

    if (file_backup_name(target, plain, sizeof plain) != 0) {
        return ENAMETOOLONG;
    }
    length = strlen(plain);
    if (length > 4 && strcmp(plain + length - 4, ".bak") == 0) {
        plain[length - 4] = '\0';
    }
    written = snprintf(name, size, "%s.~%lu~", plain, n);
    if (written < 0 || conv_size(written) >= size) {
        return ENAMETOOLONG;
    }

    return 0;
}


/* Make the next numbered backup and remove the oldest ones so that no more
 * than backup_keep stay.  The number is one above the highest which exists. */
static int
make_numbered_backup(const char *target, const struct stat *old)
{
    char name[PATH_MAX];
    struct stat info;
    unsigned long highest = 0;
    unsigned long n;
    unsigned long first;
    int number;

    if (backup_directory[0] != '\0') {
        number = make_directories(backup_directory);
        if (number != 0) {
            return number;
        }
    }

    /* Look at the numbers from the top: the highest one is where the run of
     * existing backups ends, which a gap (a removed one) does not hide. */
    for (n = 1; n <= FILE_BACKUP_SCAN; n++) {
        number = numbered_name(target, n, name, sizeof name);
        if (number != 0) {
            return number;
        }
        if (lstat(name, &info) == 0) {
            highest = n;
        }
    }
    number = numbered_name(target, highest + 1, name, sizeof name);
    if (number != 0) {
        return number;
    }
    number = make_backup_to(target, name, old);
    if (number != 0) {
        return number;
    }
    first = highest + 1 > backup_keep ? highest + 1 - backup_keep : 0;
    for (n = 1; n <= first; n++) {
        if (numbered_name(target, n, name, sizeof name) == 0) {
            unlink(name);
        }
    }

    return 0;
}


/* Make the backup of the old file as the policy says. */
static int
make_backup(const char *target, const struct stat *old, int policy)
{
    char name[PATH_MAX];

    if (policy == FILE_BACKUP_NUMBERED) {
        return make_numbered_backup(target, old);
    }
    if (file_backup_name(target, name, sizeof name) != 0) {
        return ENAMETOOLONG;
    }

    return make_backup_to(target, name, old);
}


/* Write the directory entry to the disk; a failure does not matter. */
static void
flush_directory(const char *target)
{
    char directory[PATH_MAX];
    char *slash;
    int fd;

    snprintf(directory, sizeof directory, "%s", target);
    slash = strrchr(directory, '/');
    if (slash == NULL) {
        strcpy(directory, ".");
    } else if (slash == directory) {
        directory[1] = '\0';
    } else {
        *slash = '\0';
    }
    fd = open(directory, O_RDONLY);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
}


/* The name of the temporary file: in the directory of the target. */
static int
temp_name(const char *target, char *name, size_t size)
{
    const char *slash = strrchr(target, '/');
    const char *base = slash != NULL ? slash + 1 : target;
    size_t directory = slash != NULL ? conv_size(slash - target + 1) : 0;
    int length;
    size_t used;

    if (directory + TEMP_BASE_LIMIT + 16 > size) {
        return 1;
    }
    memcpy(name, target, directory);
    length = snprintf(name + directory, size - directory,
                      ".%.*s.bsave.XXXXXX", TEMP_BASE_LIMIT, base);
    used = conv_size(length);

    return length < 0 || used >= size - directory;
}


/* Make the temporary file complete; returns zero or an error number.  "old"
 * is the target as it was, or NULL. */
static int
fill_temp(const struct file *file, int fd, const struct stat *old,
          struct stat *result)
{
    struct writer writer;
    mode_t mode;
    uid_t no_owner = 0;
    int owner_failed;

    writer.fd = fd;
    writer.number = 0;
    if (buffer_save(file->buffer, write_sink, &writer) != 0) {
        return writer.number != 0 ? writer.number : EIO;
    }
    if (old != NULL) {
        mode = old->st_mode & 07777;
        no_owner--;
        owner_failed = fchown(fd, old->st_uid, old->st_gid);
        if (owner_failed != 0) {
            owner_failed = fchown(fd, no_owner, old->st_gid);
        }
    } else {
        mode = umask(0);
        umask(mode);
        mode = 0666 & ~mode;
    }
    /* The owner and group may not be ours to give; the mode is what matters,
     * so a failure to copy the owner is not an error. */
    if (fchmod(fd, mode) != 0) {
        return errno;
    }
    if (ops->fsync(fd) != 0) {
        return errno;
    }
    if (fstat(fd, result) != 0) {
        return errno;
    }

    return 0;
}


enum files_status
file_save(struct file *file, int force, char *message, size_t size)
{
    char target[PATH_MAX];
    char temp[PATH_MAX];
    struct file_identity now;
    struct stat old;
    struct stat written;
    int number;
    int fd;
    int have_old;

    message[0] = '\0';
    if (buffer_refuse(file->buffer) != 0) {
        snprintf(message, size, "Buffer is read only.");

        return FILES_ERROR;
    }
    if (file->path == NULL) {
        snprintf(message, size, "There is no file name.");

        return FILES_NO_PATH;
    }
    if (file->backend != NULL) {
        return file->backend->save(file->backend_context, file, force,
                                   message, size);
    }
    number = resolve_target(file->path, target, sizeof target);
    if (number == 0) {
        number = disk_identity(target, &now, &old);
    }
    if (number != 0) {
        say_errno(message, size, file->path, number);

        return FILES_ERROR;
    }
    have_old = now.exists;
    if (have_old != 0 && S_ISREG(old.st_mode) == 0) {
        say(message, size, file->path,
            S_ISDIR(old.st_mode) != 0 ? "is a directory" :
            "not a regular file");

        return FILES_ERROR;
    }
    if (force == 0 && identity_same(&now, &file->identity) == 0) {
        say(message, size, file->path,
            "the file was changed on the disk after it was read");

        return FILES_CHANGED;
    }
    if (file->write_anyway == 0 && have_old != 0 &&
        access(target, W_OK) != 0 && errno == EACCES) {
        say(message, size, file->path, "the file is read only on the disk");

        return FILES_READ_ONLY;
    }
    if (temp_name(target, temp, sizeof temp) != 0) {
        say_errno(message, size, file->path, ENAMETOOLONG);

        return FILES_ERROR;
    }
    fd = mkstemp(temp);
    if (fd < 0) {
        say_errno(message, size, file->path, errno);

        return FILES_ERROR;
    }
    number = fill_temp(file, fd, have_old != 0 ? &old : NULL, &written);
    if (number == 0 && ops->close(fd) != 0) {
        number = errno;
        fd = -1;
    }
    if (number != 0) {
        if (fd >= 0) {
            close(fd);
        }
        unlink(temp);
        say_errno(message, size, file->path, number);

        return FILES_ERROR;
    }
    if (have_old != 0 && file->backup != FILE_BACKUP_NONE &&
        (file->saved_once == 0 || file->backup != FILE_BACKUP_ONCE)) {
        number = make_backup(target, &old, file->backup);
        if (number != 0) {
            unlink(temp);
            say_errno(message, size, file->path, number);

            return FILES_ERROR;
        }
    }
    if (ops->rename(temp, target) != 0) {
        number = errno;
        unlink(temp);
        say_errno(message, size, file->path, number);

        return FILES_ERROR;
    }
    flush_directory(target);
    buffer_mark_saved(file->buffer);
    identity_of(&written, &file->identity);
    file->saved_once = 1;

    return FILES_OK;
}


enum files_status
file_save_as_allowed(struct file *file, int force, int write_anyway,
                     char *message, size_t size)
{
    int before = file->write_anyway;
    enum files_status status;

    file->write_anyway = write_anyway;
    status = file_save(file, force, message, size);
    file->write_anyway = before;

    return status;
}
