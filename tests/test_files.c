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
 * Unit test of files: saving (a new file, an existing one, a symbolic link,
 * failures of every system call of a save), the backup rule, byte exact round
 * trips, the check of the file on the disk, reading (a missing file, a
 * directory, an unreadable file, a pipe), the output name, and the count of
 * modified files.  No display is needed.  The files are made in a directory
 * which mkdtemp makes inside TMPDIR, and it is removed at the end.  Nothing
 * waits and nothing depends on the clock: a modification time is set with
 * utimensat.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root[256];
static char message[512];


/* Helpers. */

static void
path_in(char *path, size_t size, const char *name)
{
    snprintf(path, size, "%s/%s", root, name);
}


static int
put_file(const char *path, const char *bytes, size_t length)
{
    FILE *stream = fopen(path, "wb");
    size_t done;

    if (stream == NULL) {
        return 1;
    }
    done = fwrite(bytes, 1, length, stream);

    return fclose(stream) != 0 || done != length;
}


/* Read a whole file; returns a block from malloc, or NULL. */
static char *
get_file(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *bytes = NULL;
    size_t used = 0;
    size_t capacity = 0;

    if (stream == NULL) {
        return NULL;
    }
    for (;;) {
        char *bigger;
        size_t got;

        if (capacity - used < 4096) {
            capacity = capacity * 2 + 8192;
            bigger = realloc(bytes, capacity);
            if (bigger == NULL) {
                free(bytes);
                fclose(stream);

                return NULL;
            }
            bytes = bigger;
        }
        got = fread(bytes + used, 1, capacity - used, stream);
        if (got == 0) {
            break;
        }
        used += got;
    }
    fclose(stream);
    *length = used;

    return bytes;
}


/* The file has exactly these bytes. */
static int
file_is(const char *path, const char *bytes, size_t length)
{
    size_t got_length = 0;
    char *got = get_file(path, &got_length);
    int same = got != NULL && got_length == length &&
        memcmp(got, bytes, length) == 0;

    free(got);

    return same;
}


#define FILE_IS(path, literal) \
    CHECK(file_is((path), (literal), sizeof (literal) - 1))


static int
text_is(const struct buffer *buffer, const char *bytes, size_t length)
{
    size_t got_length = 0;
    char *got = buffer_to_bytes(buffer, &got_length);
    int same = got != NULL && got_length == length &&
        memcmp(got, bytes, length) == 0;

    free(got);

    return same;
}


static int
exists(const char *path)
{
    struct stat info;

    return lstat(path, &info) == 0;
}


/* The directory holds exactly the names given (and nothing else, so no
 * temporary file is left behind). */
static int
dir_has_only(const char *directory, const char *const *names, size_t count)
{
    DIR *dir = opendir(directory);
    struct dirent *entry;
    size_t found = 0;
    size_t i;
    int good = 1;

    if (dir == NULL) {
        return 0;
    }
    while ((entry = readdir(dir)) != NULL) {
        int wanted = 0;

        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        for (i = 0; i < count; i++) {
            if (strcmp(entry->d_name, names[i]) == 0) {
                wanted = 1;
            }
        }
        if (wanted == 0) {
            printf("  unexpected entry: %s\n", entry->d_name);
            good = 0;
        }
        found++;
    }
    closedir(dir);

    return good != 0 && found == count;
}


static mode_t
mode_of(const char *path)
{
    struct stat info;

    if (stat(path, &info) != 0) {
        return 0;
    }

    return info.st_mode & 07777;
}


/* Remove a directory and what is in it. */
static void
remove_tree(const char *path)
{
    DIR *dir;
    struct dirent *entry;
    struct stat info;

    if (lstat(path, &info) != 0) {
        return;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        unlink(path);

        return;
    }
    chmod(path, 0700);
    dir = opendir(path);
    if (dir != NULL) {
        while ((entry = readdir(dir)) != NULL) {
            char child[PATH_MAX];

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
            remove_tree(child);
        }
        closedir(dir);
    }
    rmdir(path);
}


/* A new, empty directory inside the root; returns its path. */
static void
make_dir(char *path, size_t size, const char *name)
{
    path_in(path, size, name);
    CHECK(mkdir(path, 0755) == 0);
}


/* A file for the buffer, with the text loaded. */
struct fixture {
    struct buffer *buffer;
    struct file file;
};


static void
fixture_start(struct fixture *fixture, const char *text)
{
    fixture->buffer = buffer_new();
    CHECK(fixture->buffer != NULL);
    file_init(&fixture->file, fixture->buffer);
    CHECK(buffer_load_bytes(fixture->buffer, text, strlen(text)) == 0);
}


static void
fixture_stop(struct fixture *fixture)
{
    file_release(&fixture->file);
    buffer_free(fixture->buffer);
}


/* Open the path into a new fixture. */
static enum files_status
fixture_open(struct fixture *fixture, const char *path)
{
    fixture->buffer = buffer_new();
    CHECK(fixture->buffer != NULL);
    file_init(&fixture->file, fixture->buffer);

    return file_open(&fixture->file, path, message, sizeof message);
}


/* Put a letter at the start of the text, which makes the buffer modified. */
static void
edit(struct fixture *fixture)
{
    CHECK(buffer_insert(fixture->buffer, 0, 0, "E", 1) == 0);
}


/* The fake system calls: they log their name and one of them can fail. */
static char calls[64][16];
static int call_count;
static const char *failing;
static int fail_skip;
static int fail_errno;


static int
should_fail(const char *name)
{
    if (call_count >= 0 && call_count < 64) {
        snprintf(calls[call_count], sizeof calls[0], "%s", name);
        call_count++;
    }
    if (failing != NULL && strcmp(failing, name) == 0) {
        if (fail_skip == 0) {
            errno = fail_errno;

            return 1;
        }
        fail_skip--;
    }

    return 0;
}


static ssize_t
fake_write(int fd, const void *bytes, size_t length)
{
    return should_fail("write") != 0 ? -1 : write(fd, bytes, length);
}


static int
fake_fsync(int fd)
{
    return should_fail("fsync") != 0 ? -1 : fsync(fd);
}


static int
fake_close(int fd)
{
    int rc = close(fd);

    return should_fail("close") != 0 ? -1 : rc;
}


static int
fake_rename(const char *from, const char *to)
{
    return should_fail("rename") != 0 ? -1 : rename(from, to);
}


static int
fake_link(const char *from, const char *to)
{
    return should_fail("link") != 0 ? -1 : link(from, to);
}


static const struct file_ops fake_ops = {
    fake_write, fake_fsync, fake_close, fake_rename, fake_link
};


static void
fake_start(const char *name, int skip, int number)
{
    call_count = 0;
    failing = name;
    fail_skip = skip;
    fail_errno = number;
    file_set_ops(&fake_ops);
}


static void
fake_stop(void)
{
    file_set_ops(NULL);
    failing = NULL;
}


/* The first call of the log with this name, or -1. */
static int
first_call(const char *name)
{
    int i;

    for (i = 0; i < call_count; i++) {
        if (strcmp(calls[i], name) == 0) {
            return i;
        }
    }

    return -1;
}


static int
last_call(const char *name)
{
    int found = -1;
    int i;

    for (i = 0; i < call_count; i++) {
        if (strcmp(calls[i], name) == 0) {
            found = i;
        }
    }

    return found;
}


/* Saving. */

static void
test_save_new(void)
{
    struct fixture fixture;
    char path[PATH_MAX];
    const char *only[] = { "new.txt" };
    mode_t mask = umask(0);

    umask(mask);
    path_in(path, sizeof path, "new.txt");
    fixture_start(&fixture, "one\ntwo\n");
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_NO_PATH);
    CHECK(message[0] != '\0');
    CHECK(file_set_path(&fixture.file, path, message, sizeof message) ==
          FILES_OK);
    edit(&fixture);
    CHECK(buffer_modified(fixture.buffer) != 0);
    CHECK(file_is_modified(&fixture.file) != 0);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(path, "Eone\ntwo\n");
    CHECK(buffer_modified(fixture.buffer) == 0);
    CHECK(file_is_modified(&fixture.file) == 0);
    CHECK(mode_of(path) == (0666 & ~mask));
    CHECK(dir_has_only(root, only, 1));
    CHECK(fixture.file.identity.exists != 0);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_OK);
    fixture_stop(&fixture);
}


static void
test_save_existing(void)
{
    struct fixture fixture;
    char path[PATH_MAX];
    mode_t modes[] = { 0640, 0755, 0600, 0444 };
    size_t i;

    path_in(path, sizeof path, "mode.txt");
    for (i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        remove_tree(path);
        CHECK(put_file(path, "old\n", 4) == 0);
        CHECK(chmod(path, modes[i]) == 0);
        CHECK(fixture_open(&fixture, path) == FILES_OK);

        /* A file the person cannot write opens read only; clear that. */
        CHECK(buffer_read_only(fixture.buffer) ==
              (access(path, W_OK) != 0));
        buffer_set_read_only(fixture.buffer, 0);
        edit(&fixture);

        /* A file which the process may not write is not replaced unless the
         * caller says to write anyway; the mode is kept in either case. */
        if (access(path, W_OK) != 0) {
            CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
                  FILES_READ_ONLY);
            CHECK(strstr(message, "read only on the disk") != NULL);
            FILE_IS(path, "old\n");
            CHECK(file_save(&fixture.file, 1, message, sizeof message) ==
                  FILES_READ_ONLY);
            FILE_IS(path, "old\n");
            CHECK(fixture.file.write_anyway == 0);
        }
        CHECK(file_save_as_allowed(&fixture.file, 0, 1, message,
                                   sizeof message) == FILES_OK);
        CHECK(fixture.file.write_anyway == 0);
        FILE_IS(path, "Eold\n");
        CHECK(mode_of(path) == modes[i]);
        fixture_stop(&fixture);
        {
            char backup[PATH_MAX + 16];

            path_in(backup, sizeof backup, "mode.txt.bak");
            CHECK(mode_of(backup) == modes[i]);
            FILE_IS(backup, "old\n");
            unlink(backup);
        }
    }
}


static void
test_save_symlink(void)
{
    struct fixture fixture;
    char directory[600];
    char real[PATH_MAX];
    char link_path[PATH_MAX];
    char second[PATH_MAX];
    char text[PATH_MAX];
    char name[PATH_MAX];
    struct stat info;
    ssize_t length;

    make_dir(directory, sizeof directory, "links");
    snprintf(real, sizeof real, "%s/real.txt", directory);
    snprintf(link_path, sizeof link_path, "%s/link.txt", directory);
    snprintf(second, sizeof second, "%s/second.txt", directory);
    CHECK(put_file(real, "real\n", 5) == 0);
    CHECK(symlink("real.txt", link_path) == 0);
    CHECK(symlink("link.txt", second) == 0);

    /* A relative link, then a link to a link. */
    CHECK(fixture_open(&fixture, second) == FILES_OK);
    CHECK(text_is(fixture.buffer, "real\n", 5));
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    fixture_stop(&fixture);
    CHECK(lstat(second, &info) == 0 && S_ISLNK(info.st_mode));
    CHECK(lstat(link_path, &info) == 0 && S_ISLNK(info.st_mode));
    length = readlink(link_path, text, sizeof text - 1);
    CHECK(length == 8);
    text[length > 0 ? length : 0] = '\0';
    CHECK_TEXT(text, "real.txt");
    FILE_IS(real, "Ereal\n");
    snprintf(name, sizeof name, "%s/real.txt.bak", directory);
    FILE_IS(name, "real\n");
    CHECK(!exists(link_path) || lstat(link_path, &info) == 0);

    /* A link in another directory, and an absolute link. */
    {
        char other[600];
        char absolute[PATH_MAX];

        make_dir(other, sizeof other, "others");
        snprintf(absolute, sizeof absolute, "%s/abs.txt", other);
        CHECK(symlink(real, absolute) == 0);
        CHECK(fixture_open(&fixture, absolute) == FILES_OK);
        edit(&fixture);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        fixture_stop(&fixture);
        FILE_IS(real, "EEreal\n");
        CHECK(lstat(absolute, &info) == 0 && S_ISLNK(info.st_mode));
        snprintf(name, sizeof name, "%s/abs.txt.bak", other);
        CHECK(!exists(name));
    }

    /* A link which points to nothing: the target is made. */
    {
        char dangling[PATH_MAX];
        char target[PATH_MAX];

        snprintf(dangling, sizeof dangling, "%s/dangling.txt", directory);
        snprintf(target, sizeof target, "%s/made.txt", directory);
        CHECK(symlink("made.txt", dangling) == 0);
        fixture_start(&fixture, "made\n");
        CHECK(file_set_path(&fixture.file, dangling, message,
                            sizeof message) == FILES_OK);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        fixture_stop(&fixture);
        CHECK(lstat(dangling, &info) == 0 && S_ISLNK(info.st_mode));
        FILE_IS(target, "made\n");
    }

    /* A loop of links is an error and changes nothing. */
    {
        char loop_a[PATH_MAX];
        char loop_b[PATH_MAX];

        snprintf(loop_a, sizeof loop_a, "%s/loop_a", directory);
        snprintf(loop_b, sizeof loop_b, "%s/loop_b", directory);
        CHECK(symlink("loop_b", loop_a) == 0);
        CHECK(symlink("loop_a", loop_b) == 0);
        fixture_start(&fixture, "x\n");
        CHECK(file_set_path(&fixture.file, loop_a, message,
                            sizeof message) == FILES_OK);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_ERROR);
        CHECK(strstr(message, "loop_a") != NULL);
        fixture_stop(&fixture);
    }
}


/* A save which fails leaves the target and the directory as they were. */
static void
test_failures(void)
{
    struct fixture fixture;
    char directory[600];
    char path[PATH_MAX];
    char missing[PATH_MAX];
    const char *only[] = { "keep.txt" };
    const char *only_backup[] = { "keep.txt", "keep.txt.bak" };
    const char *calls_that_fail[] = { "write", "fsync", "close", "rename" };
    size_t i;

    make_dir(directory, sizeof directory, "fail");
    snprintf(path, sizeof path, "%s/keep.txt", directory);
    CHECK(put_file(path, "keep\n", 5) == 0);

    /* A path in a directory which is not there. */
    snprintf(missing, sizeof missing, "%s/nodir/f.txt", directory);
    fixture_start(&fixture, "text\n");
    CHECK(file_set_path(&fixture.file, missing, message, sizeof message) ==
          FILES_OK);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_ERROR);
    CHECK(strstr(message, "nodir/f.txt") != NULL);
    CHECK(strstr(message, strerror(ENOENT)) != NULL);
    CHECK(dir_has_only(directory, only, 1));
    fixture_stop(&fixture);

    /* Each system call of a save fails: the target is intact and nothing is
     * left behind, the buffer stays modified, and a second try succeeds. */
    for (i = 0; i < sizeof calls_that_fail / sizeof calls_that_fail[0]; i++) {
        CHECK(fixture_open(&fixture, path) == FILES_OK);
        edit(&fixture);
        fake_start(calls_that_fail[i], 0, ENOSPC);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_ERROR);
        fake_stop();
        CHECK(strstr(message, "keep.txt") != NULL);
        CHECK(strstr(message, strerror(ENOSPC)) != NULL);
        FILE_IS(path, "keep\n");
        {
            char backup[PATH_MAX + 16];

            snprintf(backup, sizeof backup, "%s.bak", path);
            if (exists(backup) != 0) {
                CHECK(dir_has_only(directory, only_backup, 2));
                FILE_IS(backup, "keep\n");
            } else {
                CHECK(dir_has_only(directory, only, 1));
            }
        }
        CHECK(buffer_modified(fixture.buffer) != 0);
        CHECK(first_call(calls_that_fail[i]) >= 0);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        FILE_IS(path, "Ekeep\n");
        CHECK(buffer_modified(fixture.buffer) == 0);
        fixture_stop(&fixture);
        CHECK(put_file(path, "keep\n", 5) == 0);
        {
            char backup[PATH_MAX + 16];

            snprintf(backup, sizeof backup, "%s.bak", path);
            unlink(backup);
        }
    }

    /* A write which fails after the first line. */
    fixture_start(&fixture, "a\nb\nc\nd\n");
    CHECK(file_set_path(&fixture.file, path, message, sizeof message) ==
          FILES_OK);
    fixture.file.identity.exists = 1;
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_CHANGED);
    fake_start("write", 2, EIO);
    CHECK(file_save(&fixture.file, 1, message, sizeof message) ==
          FILES_ERROR);
    fake_stop();
    CHECK(strstr(message, strerror(EIO)) != NULL);
    FILE_IS(path, "keep\n");
    CHECK(dir_has_only(directory, only, 1));
    fixture_stop(&fixture);

    /* A failure of a system call which is not an error number of the list:
     * a write which gives zero bytes counts as a full disk. */

    /* A directory as the target. */
    {
        char target[PATH_MAX];
        const char *names[] = { "keep.txt", "adir" };

        snprintf(target, sizeof target, "%s/adir", directory);
        CHECK(mkdir(target, 0755) == 0);
        fixture_start(&fixture, "x\n");
        CHECK(file_set_path(&fixture.file, target, message,
                            sizeof message) == FILES_ERROR);
        CHECK(strstr(message, "directory") != NULL);
        CHECK(fixture.file.path == NULL);
        fixture_stop(&fixture);
        CHECK(dir_has_only(directory, names, 2));
        rmdir(target);
    }

    /* A path under /proc and a device cannot be written. */
    fixture_start(&fixture, "x\n");
    CHECK(file_set_path(&fixture.file, "/proc/b-no-such-dir/f", message,
                        sizeof message) == FILES_OK);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_ERROR);
    CHECK(strstr(message, "/proc/b-no-such-dir/f") != NULL);
    CHECK(file_set_path(&fixture.file, "/dev/full", message,
                        sizeof message) == FILES_OK);
    CHECK(file_save(&fixture.file, 1, message, sizeof message) ==
          FILES_ERROR);
    CHECK(strstr(message, "/dev/full") != NULL);
    CHECK(strstr(message, "not a regular file") != NULL);
    fixture_stop(&fixture);

    /* A file which was a file when it was named and is a directory when it
     * is written. */
    {
        char swapped[PATH_MAX];
        const char *names[] = { "keep.txt", "swapped" };

        snprintf(swapped, sizeof swapped, "%s/swapped", directory);
        CHECK(put_file(swapped, "file\n", 5) == 0);
        CHECK(fixture_open(&fixture, swapped) == FILES_OK);
        CHECK(unlink(swapped) == 0);
        CHECK(mkdir(swapped, 0755) == 0);
        edit(&fixture);
        CHECK(file_save(&fixture.file, 1, message, sizeof message) ==
              FILES_ERROR);
        CHECK(strstr(message, "is a directory") != NULL);
        CHECK(dir_has_only(directory, names, 2));
        CHECK(buffer_modified(fixture.buffer) != 0);
        fixture_stop(&fixture);
        rmdir(swapped);
    }

    /* A directory which cannot be written (not when running as root). */
    if (geteuid() != 0) {
        char locked[600];
        char inside[PATH_MAX];
        const char *held[] = { "held.txt" };

        make_dir(locked, sizeof locked, "locked");
        snprintf(inside, sizeof inside, "%s/held.txt", locked);
        CHECK(put_file(inside, "held\n", 5) == 0);
        CHECK(fixture_open(&fixture, inside) == FILES_OK);
        edit(&fixture);
        CHECK(chmod(locked, 0500) == 0);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_ERROR);
        CHECK(strstr(message, strerror(EACCES)) != NULL);
        CHECK(chmod(locked, 0700) == 0);
        FILE_IS(inside, "held\n");
        CHECK(dir_has_only(locked, held, 1));
        CHECK(buffer_modified(fixture.buffer) != 0);
        fixture_stop(&fixture);
    }
}


/* The order of the system calls of a save: the data is written and flushed
 * before the temporary file replaces the target. */
static void
test_order(void)
{
    struct fixture fixture;
    char path[PATH_MAX];

    path_in(path, sizeof path, "order.txt");
    CHECK(put_file(path, "old\n", 4) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    fake_start(NULL, 0, 0);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    fake_stop();
    CHECK(first_call("write") >= 0);
    CHECK(first_call("fsync") > last_call("write"));
    CHECK(first_call("close") > first_call("fsync"));
    CHECK(first_call("link") > first_call("close"));
    CHECK(first_call("rename") > first_call("link"));
    CHECK(last_call("rename") == call_count - 1);
    CHECK(first_call("fsync") == last_call("fsync"));
    fixture_stop(&fixture);
}


/* The backup. */

static void
test_backup(void)
{
    struct fixture fixture;
    char directory[600];
    char path[PATH_MAX];
    char backup[PATH_MAX + 16];
    char plain[PATH_MAX];
    char plain_backup[PATH_MAX];
    const char *two[] = { "a.c", "a.c.bak" };
    const char *one[] = { "a.c" };

    make_dir(directory, sizeof directory, "backup");
    snprintf(path, sizeof path, "%s/a.c", directory);
    snprintf(backup, sizeof backup, "%s/a.c.bak", directory);
    snprintf(plain, sizeof plain, "%s/noext", directory);
    snprintf(plain_backup, sizeof plain_backup, "%s/noext.bak", directory);

    /* The first save keeps the old file, the second makes no backup. */
    CHECK(put_file(path, "v0\n", 3) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(backup, "v0\n");
    FILE_IS(path, "Ev0\n");
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(backup, "v0\n");
    FILE_IS(path, "EEv0\n");
    CHECK(dir_has_only(directory, two, 2));
    fixture_stop(&fixture);

    /* A new session replaces the older backup. */
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(backup, "EEv0\n");
    fixture_stop(&fixture);

    /* A name without an extension. */
    CHECK(put_file(plain, "plain\n", 6) == 0);
    CHECK(fixture_open(&fixture, plain) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(plain_backup, "plain\n");
    fixture_stop(&fixture);
    unlink(plain);
    unlink(plain_backup);
    unlink(backup);

    /* Backups off: none; the setting is returned. */
    CHECK(put_file(path, "v0\n", 3) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(fixture.file.backup == 1);
    CHECK(file_set_backup(&fixture.file, 0) == 1);
    CHECK(file_set_backup(&fixture.file, 0) == 0);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    CHECK(dir_has_only(directory, one, 1));

    /* Switched on later: the first save is used up, so there is none. */
    CHECK(file_set_backup(&fixture.file, 1) == 0);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    CHECK(dir_has_only(directory, one, 1));
    fixture_stop(&fixture);

    /* A file which did not exist has no old file: no backup, now or later. */
    unlink(path);
    fixture_start(&fixture, "new\n");
    CHECK(file_set_path(&fixture.file, path, message, sizeof message) ==
          FILES_OK);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    CHECK(dir_has_only(directory, one, 1));

    /* A new output name starts the count again. */
    CHECK(file_set_path(&fixture.file, plain, message, sizeof message) ==
          FILES_OK);
    CHECK(put_file(plain, "other\n", 6) == 0);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_CHANGED);
    CHECK(file_save(&fixture.file, 1, message, sizeof message) == FILES_OK);
    FILE_IS(plain_backup, "other\n");
    fixture_stop(&fixture);
}


/* The directory of the backups (backup::dir). */

static int
has_hex_name(const char *name, const char *prefix)
{
    size_t length = strlen(name);
    size_t plain = strlen(prefix);
    size_t i;

    if (length != plain + 16 + 4 || strncmp(name, prefix, plain) != 0 ||
        strcmp(name + length - 4, ".bak") != 0) {
        return 0;
    }
    for (i = plain; i < plain + 16; i++) {
        if (strchr("0123456789abcdef", name[i]) == NULL) {
            return 0;
        }
    }

    return 1;
}


static void
test_backup_dir(void)
{
    struct fixture fixture;
    char directory[600];
    char other[600];
    char path[PATH_MAX];
    char path2[PATH_MAX];
    char store[PATH_MAX];
    char name[PATH_MAX * 2];
    char name2[PATH_MAX * 2];
    char link_path[PATH_MAX * 2];
    char long_path[PATH_MAX * 2];
    char long_name[256];
    const char *only[] = { "x.c" };
    const char *base;

    make_dir(directory, sizeof directory, "bkfiles");
    make_dir(other, sizeof other, "bkother");
    snprintf(path, sizeof path, "%s/x.c", directory);
    snprintf(path2, sizeof path2, "%s/x.c", other);
    snprintf(store, sizeof store, "%s/made/deeper", root);
    CHECK(file_backup_dir()[0] == '\0');

    /* With no directory the name is as it was. */
    CHECK(file_backup_name(path, name, sizeof name) == 0);
    snprintf(name2, sizeof name2, "%s.bak", path);
    CHECK(strcmp(name, name2) == 0);

    /* The directory is made, with its parents, with the mode 0700; the
     * backup goes there and not next to the file. */
    file_set_backup_dir(store);
    CHECK(strcmp(file_backup_dir(), store) == 0);
    CHECK(file_backup_name(path, name, sizeof name) == 0);
    snprintf(name2, sizeof name2, "%s/x.c.", store);
    CHECK(strncmp(name, name2, strlen(name2)) == 0);
    base = strrchr(name, '/') + 1;
    CHECK(has_hex_name(base, "x.c."));
    CHECK(exists(store) == 0);
    CHECK(put_file(path, "v0\n", 3) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(name, "v0\n");
    FILE_IS(path, "Ev0\n");
    CHECK(dir_has_only(directory, only, 1));
    CHECK(mode_of(store) == 0700);
    snprintf(name2, sizeof name2, "%s/made", root);
    CHECK(mode_of(name2) == 0700);

    /* A later save of the session makes no backup; a new session replaces
     * the old one. */
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(name, "v0\n");
    fixture_stop(&fixture);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(name, "EEv0\n");
    fixture_stop(&fixture);

    /* A file of the same name in another directory has a backup of its own. */
    CHECK(put_file(path2, "other\n", 6) == 0);
    CHECK(file_backup_name(path2, name2, sizeof name2) == 0);
    CHECK(strcmp(name, name2) != 0);
    CHECK(fixture_open(&fixture, path2) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(name2, "other\n");
    FILE_IS(name, "EEv0\n");
    fixture_stop(&fixture);

    /* A symbolic link to the file has the backup of the file. */
    snprintf(link_path, sizeof link_path, "%s/link.c", other);
    CHECK(symlink(path2, link_path) == 0);
    CHECK(file_backup_name(link_path, name2, sizeof name2) == 0);
    CHECK(file_backup_name(path2, name, sizeof name) == 0);
    CHECK(strcmp(strrchr(name2, '.') - 16, strrchr(name, '.') - 16) == 0);
    unlink(link_path);

    /* A long file name is cut, and the backup is still made. */
    memset(long_name, 'n', 200);
    long_name[200] = '\0';
    snprintf(long_path, sizeof long_path, "%s/%s", directory, long_name);
    CHECK(put_file(long_path, "long\n", 5) == 0);
    CHECK(fixture_open(&fixture, long_path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    CHECK(file_backup_name(long_path, name, sizeof name) == 0);
    CHECK(strlen(strrchr(name, '/') + 1) <= 120 + 1 + 16 + 4);
    FILE_IS(name, "long\n");
    fixture_stop(&fixture);
    unlink(long_path);

    /* A name which does not fit is refused. */
    CHECK(file_backup_name(path, name, 10) != 0);

    /* A directory which cannot be made: a file stands in the way.  The save
     * fails and the file is as it was. */
    snprintf(name2, sizeof name2, "%s/blocked", root);
    CHECK(put_file(name2, "x", 1) == 0);
    file_set_backup_dir(name2);
    CHECK(put_file(path, "v0\n", 3) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_ERROR);
    FILE_IS(path, "v0\n");
    fixture_stop(&fixture);
    file_set_backup_dir("");
    CHECK(file_backup_dir()[0] == '\0');
    CHECK(file_backup_name(path, name, sizeof name) == 0);
    snprintf(name2, sizeof name2, "%s.bak", path);
    CHECK(strcmp(name, name2) == 0);

    /* NULL is the same as an empty directory. */
    file_set_backup_dir(store);
    file_set_backup_dir(NULL);
    CHECK(file_backup_dir()[0] == '\0');
}


static void
test_backup_copy_and_failure(void)
{
    struct fixture fixture;
    char directory[600];
    char path[PATH_MAX];
    char backup[PATH_MAX + 16];
    const char *two[] = { "c.txt", "c.txt.bak" };
    const char *with_dir[] = { "c.txt", "c.txt.bak" };

    make_dir(directory, sizeof directory, "copy");
    snprintf(path, sizeof path, "%s/c.txt", directory);
    snprintf(backup, sizeof backup, "%s/c.txt.bak", directory);

    /* A system which refuses a link: the backup is a copy. */
    CHECK(put_file(path, "old\n", 4) == 0);
    CHECK(chmod(path, 0640) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    fake_start("link", 0, EPERM);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    fake_stop();
    FILE_IS(backup, "old\n");
    FILE_IS(path, "Eold\n");
    CHECK(mode_of(backup) == 0640);
    CHECK(dir_has_only(directory, two, 2));
    fixture_stop(&fixture);
    unlink(backup);

    /* A backup which cannot be made is an error and the target is intact. */
    CHECK(put_file(path, "old\n", 4) == 0);
    CHECK(mkdir(backup, 0755) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_ERROR);
    CHECK(strstr(message, "c.txt") != NULL);
    FILE_IS(path, "old\n");
    CHECK(dir_has_only(directory, with_dir, 2));
    CHECK(buffer_modified(fixture.buffer) != 0);
    CHECK(file_set_backup(&fixture.file, 0) == 1);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(path, "Eold\n");
    fixture_stop(&fixture);
}


/* Round trips. */

static void
test_round_trip(void)
{
    struct sample {
        const char *bytes;
        size_t length;
    };
    static const char all[] =
        "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0b\x0c\x0e\x0f"
        "\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f"
        "\x7f\x80\x81\xc0\xc1\xfe\xff\xe2\x82\xac\xed\xa0\x80\xf4\x90\x80";
    static const struct sample samples[] = {
        { "", 0 },
        { "\n", 1 },
        { "\r\n", 2 },
        { "\r", 1 },
        { "\n\n\n", 3 },
        { "abc", 3 },
        { "abc\n", 4 },
        { "a\0b\n", 4 },
        { "\0", 1 },
        { "\0\0\0\0", 4 },
        { "a\x1a" "b\n", 4 },
        { "\x1a", 1 },
        { "text\x1a", 5 },
        { "a\r\nb\nc\rd", 8 },
        { "a\rb\r\nc\n\rd\n", 11 },
        { "\r\r\n\n\r", 5 },
        { "tab\there\t\n", 10 },
        { "\xc3\xa9\xe2\x82\xac\n\xf0\x9f\x98\x80", 11 },
        { all, sizeof all - 1 }
    };
    char from[PATH_MAX];
    char to[PATH_MAX];
    char big_path[PATH_MAX];
    size_t i;
    char *big;
    size_t big_length = 300000;
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz";

    path_in(from, sizeof from, "rt-from");
    path_in(to, sizeof to, "rt-to");
    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        struct fixture fixture;

        remove_tree(from);
        remove_tree(to);
        CHECK(put_file(from, samples[i].bytes, samples[i].length) == 0);

        /* Read and write to another name. */
        CHECK(fixture_open(&fixture, from) == FILES_OK);
        CHECK(text_is(fixture.buffer, samples[i].bytes, samples[i].length));
        CHECK(buffer_modified(fixture.buffer) == 0);
        CHECK(file_set_path(&fixture.file, to, message, sizeof message) ==
              FILES_OK);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        CHECK(file_is(to, samples[i].bytes, samples[i].length));
        fixture_stop(&fixture);

        /* Read and write over itself, with no edit. */
        CHECK(fixture_open(&fixture, from) == FILES_OK);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        CHECK(file_is(from, samples[i].bytes, samples[i].length));
        fixture_stop(&fixture);

        /* The buffer made from the bytes, written to a new file. */
        remove_tree(to);
        fixture_start(&fixture, "");
        CHECK(buffer_load_bytes(fixture.buffer, samples[i].bytes,
                                samples[i].length) == 0);
        CHECK(file_set_path(&fixture.file, to, message, sizeof message) ==
              FILES_OK);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        CHECK(file_is(to, samples[i].bytes, samples[i].length));
        fixture_stop(&fixture);
    }

    /* A big file, with a very long line. */
    big = malloc(big_length);
    CHECK(big != NULL);
    if (big != NULL) {
        struct fixture fixture;

        for (i = 0; i < big_length; i++) {
            big[i] = i % 1000 == 999 ? '\n' : letters[i % 26];
        }
        memset(big + 1000, 'x', 100000);
        path_in(big_path, sizeof big_path, "big");
        CHECK(put_file(big_path, big, big_length) == 0);
        CHECK(fixture_open(&fixture, big_path) == FILES_OK);
        CHECK(file_set_path(&fixture.file, to, message, sizeof message) ==
              FILES_OK);
        remove_tree(to);
        CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
              FILES_OK);
        CHECK(file_is(to, big, big_length));
        fixture_stop(&fixture);
        free(big);
    }
}


/* The file on the disk. */

static void
set_time(const char *path, long seconds)
{
    struct timespec times[2];

    times[0].tv_sec = seconds;
    times[0].tv_nsec = 0;
    times[1].tv_sec = seconds;
    times[1].tv_nsec = 0;
    CHECK(utimensat(AT_FDCWD, path, times, 0) == 0);
}


static void
test_identity(void)
{
    struct fixture fixture;
    char path[PATH_MAX];
    char other[600];

    path_in(path, sizeof path, "id.txt");
    path_in(other, sizeof other, "id-other.txt");
    CHECK(put_file(path, "one\n", 4) == 0);
    set_time(path, 1000000);

    /* Nothing changed: a save is allowed, and a second one too. */
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(path, "EEone\n");
    fixture_stop(&fixture);

    /* Another program changes the bytes but the clock of the file system
     * gives the old time again: the size tells the difference. */
    set_time(path, 1000000);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(put_file(path, "twelve bytes\n", 13) == 0);
    set_time(path, 1000000);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_CHANGED);
    fixture_stop(&fixture);
    CHECK(put_file(path, "EEone\n", 6) == 0);
    set_time(path, 1000000);

    /* Another program changes the time of the file (as a write does). */
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    set_time(path, 2000000);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_CHANGED);
    CHECK(strstr(message, "id.txt") != NULL);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_CHANGED);
    FILE_IS(path, "EEone\n");
    CHECK(buffer_modified(fixture.buffer) != 0);
    CHECK(file_save(&fixture.file, 1, message, sizeof message) == FILES_OK);
    FILE_IS(path, "EEEone\n");
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_OK);
    fixture_stop(&fixture);

    /* Another program replaces the file by another one of the same time. */
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(put_file(other, "replaced\n", 9) == 0);
    set_time(other, 2000000);
    set_time(path, 2000000);
    CHECK(rename(other, path) == 0);
    set_time(path, 2000000);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_CHANGED);
    FILE_IS(path, "replaced\n");
    fixture_stop(&fixture);

    /* The file is removed after it was read. */
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(unlink(path) == 0);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_CHANGED);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_CHANGED);
    CHECK(!exists(path));
    CHECK(file_save(&fixture.file, 1, message, sizeof message) == FILES_OK);
    FILE_IS(path, "Ereplaced\n");
    fixture_stop(&fixture);

    /* A file which was missing when it was opened is made by another
     * program before the save. */
    CHECK(unlink(path) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_NEW);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_OK);
    CHECK(put_file(path, "theirs\n", 7) == 0);
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_CHANGED);
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_CHANGED);
    FILE_IS(path, "theirs\n");
    fixture_stop(&fixture);

    /* The check finds out about a file with no name. */
    fixture_start(&fixture, "");
    CHECK(file_check_disk(&fixture.file, message, sizeof message) ==
          FILES_NO_PATH);
    fixture_stop(&fixture);
}


/* Reading. */

static void
test_read(void)
{
    struct fixture fixture;
    char path[PATH_MAX];
    char directory[600];
    char pipe_path[PATH_MAX];
    struct buffer *buffer;
    struct file file;

    /* A file. */
    path_in(path, sizeof path, "read.txt");
    CHECK(put_file(path, "a\nb", 3) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(text_is(fixture.buffer, "a\nb", 3));
    CHECK(buffer_modified(fixture.buffer) == 0);
    CHECK_TEXT(fixture.file.path, path);
    CHECK(fixture.file.identity.exists != 0);
    fixture_stop(&fixture);

    /* A missing file: an empty buffer which remembers the name. */
    path_in(path, sizeof path, "not-there.txt");
    fixture_start(&fixture, "text\n");
    CHECK(file_open(&fixture.file, path, message, sizeof message) ==
          FILES_NEW);
    CHECK(buffer_size(fixture.buffer) == 0);
    CHECK(buffer_modified(fixture.buffer) == 0);
    CHECK_TEXT(fixture.file.path, path);
    CHECK(fixture.file.identity.exists == 0);
    CHECK(strstr(message, "not-there.txt") != NULL);
    CHECK(!exists(path));
    fixture_stop(&fixture);

    /* A directory is an error which changes nothing. */
    make_dir(directory, sizeof directory, "adir-read");
    path_in(path, sizeof path, "keep-this.txt");
    CHECK(put_file(path, "k\n", 2) == 0);
    CHECK(fixture_open(&fixture, path) == FILES_OK);
    CHECK(file_open(&fixture.file, directory, message, sizeof message) ==
          FILES_ERROR);
    CHECK(strstr(message, "adir-read") != NULL);
    CHECK(strstr(message, "directory") != NULL);
    CHECK(text_is(fixture.buffer, "k\n", 2));
    CHECK_TEXT(fixture.file.path, path);
    fixture_stop(&fixture);

    /* A pipe is not read (it would wait for ever). */
    path_in(pipe_path, sizeof pipe_path, "a-pipe");
    CHECK(mkfifo(pipe_path, 0600) == 0);
    CHECK(fixture_open(&fixture, pipe_path) == FILES_ERROR);
    CHECK(strstr(message, "not a regular file") != NULL);
    CHECK(fixture.file.path == NULL);
    fixture_stop(&fixture);

    /* An empty name. */
    CHECK(fixture_open(&fixture, "") == FILES_ERROR);
    CHECK(message[0] != '\0');
    fixture_stop(&fixture);

    /* A file which cannot be read (not when running as root). */
    if (geteuid() != 0) {
        char secret[PATH_MAX];

        path_in(secret, sizeof secret, "secret.txt");
        CHECK(put_file(secret, "s\n", 2) == 0);
        CHECK(chmod(secret, 0) == 0);
        CHECK(fixture_open(&fixture, secret) == FILES_ERROR);
        CHECK(strstr(message, "secret.txt") != NULL);
        CHECK(strstr(message, strerror(EACCES)) != NULL);
        CHECK(fixture.file.path == NULL);
        fixture_stop(&fixture);
        chmod(secret, 0600);
    }

    /* A path through a file is not a directory. */
    path_in(path, sizeof path, "read.txt");
    {
        char below[PATH_MAX + 16];

        snprintf(below, sizeof below, "%s/below", path);
        CHECK(fixture_open(&fixture, below) == FILES_ERROR);
        CHECK(strstr(message, strerror(ENOTDIR)) != NULL);
        fixture_stop(&fixture);
    }

    /* A file with no name when it is released. */
    buffer = buffer_new();
    file_init(&file, buffer);
    file_release(&file);
    file_release(&file);
    buffer_free(buffer);
}


/* The output name. */

static void
test_output_name(void)
{
    struct fixture fixture;
    char first[PATH_MAX];
    char second[PATH_MAX];
    char directory[600];

    path_in(first, sizeof first, "first.txt");
    path_in(second, sizeof second, "second.txt");
    CHECK(put_file(first, "first\n", 6) == 0);
    CHECK(fixture_open(&fixture, first) == FILES_OK);
    edit(&fixture);
    CHECK(file_set_path(&fixture.file, second, message, sizeof message) ==
          FILES_OK);
    CHECK_TEXT(fixture.file.path, second);
    CHECK(fixture.file.identity.exists == 0);
    CHECK(fixture.file.saved_once == 0);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(second, "Efirst\n");
    FILE_IS(first, "first\n");
    CHECK(fixture.file.identity.exists != 0);
    CHECK(buffer_modified(fixture.buffer) == 0);

    /* A directory and an empty name change nothing. */
    make_dir(directory, sizeof directory, "adir-name");
    CHECK(file_set_path(&fixture.file, directory, message, sizeof message) ==
          FILES_ERROR);
    CHECK(file_set_path(&fixture.file, "", message, sizeof message) ==
          FILES_ERROR);
    CHECK_TEXT(fixture.file.path, second);
    CHECK(fixture.file.identity.exists != 0);

    /* The old name is released and the new one is a copy of the text. */
    {
        char text[PATH_MAX];

        snprintf(text, sizeof text, "%s", second);
        CHECK(file_set_path(&fixture.file, first, message, sizeof message) ==
              FILES_OK);
        text[0] = '#';
        CHECK_TEXT(fixture.file.path, first);
    }
    fixture_stop(&fixture);
}


static void
test_modified_count(void)
{
    struct buffer *a = buffer_new();
    struct buffer *b = buffer_new();
    struct buffer *c = buffer_new();
    struct file files[3];
    char backup[10];

    file_init(&files[0], a);
    file_init(&files[1], b);
    file_init(&files[2], c);
    CHECK(files_modified_count(files, 3) == 0);
    CHECK(files_modified_count(files, 0) == 0);
    CHECK(buffer_insert(b, 0, 0, "x", 1) == 0);
    CHECK(files_modified_count(files, 3) == 1);
    CHECK(buffer_insert(c, 0, 0, "y", 1) == 0);
    CHECK(files_modified_count(files, 3) == 2);
    CHECK(files_modified_count(files, 1) == 0);
    CHECK(file_is_modified(&files[0]) == 0);
    CHECK(file_is_modified(&files[1]) != 0);
    buffer_mark_saved(b);
    CHECK(files_modified_count(files, 3) == 1);
    file_release(&files[0]);
    file_release(&files[1]);
    file_release(&files[2]);
    buffer_free(a);
    buffer_free(b);
    buffer_free(c);

    CHECK(file_backup_name("a.c", backup, sizeof backup) == 0);
    CHECK_TEXT(backup, "a.c.bak");
    CHECK(file_backup_name("abc.def", backup, sizeof backup) != 0);
    CHECK(file_backup_name("abc.de", backup, sizeof backup) != 0);
    CHECK(file_backup_name("abc.d", backup, sizeof backup) == 0);
    CHECK_TEXT(backup, "abc.d.bak");
}


/* A name of 255 bytes, the longest a directory entry may have, can be saved
 * (the temporary name is made shorter), and a name which is too long for the
 * system is an error. */
static void
test_long_names(void)
{
    struct fixture fixture;
    char name[300];
    char path[PATH_MAX];
    char directory[600];

    make_dir(directory, sizeof directory, "long");
    memset(name, 'n', 255);
    name[255] = '\0';
    snprintf(path, sizeof path, "%s/%s", directory, name);
    fixture_start(&fixture, "long\n");
    CHECK(file_set_path(&fixture.file, path, message, sizeof message) ==
          FILES_OK);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    FILE_IS(path, "long\n");
    edit(&fixture);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) == FILES_OK);
    fixture_stop(&fixture);

    memset(name, 'm', 256);
    name[256] = '\0';
    snprintf(path, sizeof path, "%s/%s", directory, name);
    fixture_start(&fixture, "long\n");
    CHECK(file_set_path(&fixture.file, path, message, sizeof message) ==
          FILES_OK);
    CHECK(file_save(&fixture.file, 0, message, sizeof message) ==
          FILES_ERROR);
    fixture_stop(&fixture);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char template[256];

    snprintf(template, sizeof template, "%s/bfilesXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    snprintf(root, sizeof root, "%s", template);

    test_save_new();
    test_save_existing();
    test_save_symlink();
    test_failures();
    test_order();
    test_backup();
    test_backup_dir();
    test_backup_copy_and_failure();
    test_round_trip();
    test_identity();
    test_read();
    test_output_name();
    test_modified_count();
    test_long_names();

    remove_tree(root);
    if (failures != 0) {
        printf("test_files: %d checks failed\n", failures);

        return 1;
    }
    printf("test_files: all checks passed\n");

    return 0;
}
