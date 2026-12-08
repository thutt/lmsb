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

/*
 * Unit test of the autosave, with a clock which the test moves: the name of a
 * recovery file, the settings, the idle time and the forced interval, the
 * time until the next write, removal after a save, failures (the old recovery
 * file stays whole and the retry waits), the recovery file which waits at the
 * next start, and recovering it.  No display is needed, nothing waits and the
 * real clock is never read.
 */

#define _POSIX_C_SOURCE 200809L

#include "autosave.h"
#include "buffer.h"
#include "check.h"
#include "config.h"
#include "files.h"
#include "session_helpers.h"

#include <fcntl.h>
#include <sys/stat.h>

static char root[PATH_MAX];
static char directory[PATH_MAX];
static char message[PATH_MAX * 3];

struct subject {
    struct buffer *buffer;
    struct file file;
};


static void
make_subject(struct subject *subject, const char *name, const char *text)
{
    char path[PATH_MAX];
    char note[300];

    subject->buffer = buffer_new();
    CHECK(subject->buffer != NULL);
    file_init(&subject->file, subject->buffer);
    helper_path(root, name, path, sizeof path);
    if (text != NULL) {
        CHECK(helper_put(path, text, strlen(text)) == 0);
    }
    CHECK(file_open(&subject->file, path, note, sizeof note) != FILES_ERROR);
}


static void
free_subject(struct subject *subject)
{
    file_release(&subject->file);
    buffer_free(subject->buffer);
}


/* Type something into the buffer: it is modified and has a new change. */
static void
type(struct subject *subject, const char *text)
{
    size_t line = 0;
    size_t offset = 0;

    buffer_end_position(subject->buffer, &line, &offset);
    CHECK(buffer_insert(subject->buffer, line, offset, text,
                        strlen(text)) == 0);
}


static void
fresh(struct autosave *autosave)
{
    helper_now = 1000000;
    autosave_init(autosave, helper_clock, NULL);
    snprintf(autosave->directory, sizeof autosave->directory, "%s",
             directory);
}


/* The recovery file of a subject. */
static void
recovery_of(const struct autosave *autosave, const struct subject *subject,
            char *path)
{
    CHECK(autosave_recovery_path(autosave, subject->file.path, path,
                                 PATH_MAX * 2) == 0);
}


static void
test_names(void)
{
    struct autosave autosave;
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char want[PATH_MAX * 2];
    char tiny[10];
    char long_a[600];
    char long_b[600];
    char cwd[PATH_MAX];
    const char *base;

    autosave_init(&autosave, helper_clock, NULL);
    CHECK(autosave_recovery_path(&autosave, "/a/b.c", path, sizeof path) !=
          0);
    snprintf(autosave.directory, sizeof autosave.directory, "/rec");
    CHECK(autosave_recovery_path(&autosave, "/home/u/a-b_c.d", path,
                                 sizeof path) == 0);
    CHECK_TEXT(path, "/rec/%2Fhome%2Fu%2Fa-b_c.d.asv");
    CHECK(autosave_recovery_path(&autosave, "/x y/\xc3\xa9%", path,
                                 sizeof path) == 0);
    CHECK_TEXT(path, "/rec/%2Fx%20y%2F%C3%A9%25.asv");
    CHECK(autosave_recovery_path(&autosave, "", path, sizeof path) != 0);
    CHECK(autosave_recovery_path(&autosave, "/a/b.c", tiny, sizeof tiny) !=
          0);

    /* A relative path gets the working directory. */
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    CHECK(autosave_recovery_path(&autosave, "rel.c", path, sizeof path) == 0);
    snprintf(want, sizeof want, "%s/rel.c", cwd);
    CHECK(autosave_recovery_path(&autosave, want, other, sizeof other) == 0);
    CHECK_TEXT(path, other);

    /* Different paths have different names. */
    CHECK(autosave_recovery_path(&autosave, "/a/b", path, sizeof path) == 0);
    CHECK(autosave_recovery_path(&autosave, "/a%2Fb", other, sizeof other) ==
          0);
    CHECK(strcmp(path, other) != 0);

    /* A name which would be too long keeps its end and a hash of the whole;
     * two paths with the same end still differ. */
    memset(long_a, 'x', sizeof long_a);
    memcpy(long_b, long_a, sizeof long_b);
    long_a[0] = '/';
    long_b[0] = '/';
    long_a[1] = 'a';
    long_b[1] = 'b';
    long_a[599] = '\0';
    long_b[599] = '\0';
    CHECK(autosave_recovery_path(&autosave, long_a, path, sizeof path) == 0);
    CHECK(autosave_recovery_path(&autosave, long_b, other, sizeof other) == 0);
    CHECK(strcmp(path, other) != 0);
    base = strrchr(path, '/');
    CHECK(base != NULL && strlen(base + 1) < 255);
    CHECK(base != NULL && strlen(base + 1) > 100);
    CHECK(strlen(path) > 0 && strcmp(path + strlen(path) - 4, ".asv") == 0);
    CHECK(autosave_recovery_path(&autosave, long_a, tiny, sizeof tiny) != 0);
}


static void
test_settings(void)
{
    struct autosave autosave;
    struct config config;
    char path[PATH_MAX];

    CHECK(autosave_default_directory("/xdg", "/home/u", path, sizeof path) ==
          0);
    CHECK_TEXT(path, "/xdg/lmsb/recovery");
    CHECK(autosave_default_directory("", "/home/u", path, sizeof path) == 0);
    CHECK_TEXT(path, "/home/u/.local/state/lmsb/recovery");
    CHECK(autosave_default_directory(NULL, NULL, path, sizeof path) != 0);
    CHECK(autosave_default_directory("/xdg", "/h", path, 5) != 0);

    helper_now = 424242;
    autosave_init(&autosave, helper_clock, NULL);
    CHECK(autosave.last_activity == 424242);
    CHECK(autosave.enabled == 1);
    CHECK(autosave.idle_ms == AUTOSAVE_IDLE_MS);
    CHECK(autosave.interval_ms == AUTOSAVE_INTERVAL_MS);
    CHECK(AUTOSAVE_IDLE_MS == 30000 && AUTOSAVE_INTERVAL_MS == 300000);
    CHECK(autosave.directory[0] == '\0');

    config_init(&config);
    autosave_configure(&autosave, &config, "/fallback");
    CHECK(autosave.enabled == 1);
    CHECK(autosave.idle_ms == 30000 && autosave.interval_ms == 300000);
    CHECK_TEXT(autosave.directory, "/fallback");
    autosave_configure(&autosave, &config, NULL);
    CHECK(autosave.directory[0] == '\0');

    CHECK(config_set(&config, "autosave", "false") == CONFIG_SET_OK);
    CHECK(config_set(&config, "autosave::idle", "7") == CONFIG_SET_OK);
    CHECK(config_set(&config, "autosave::interval", "99") == CONFIG_SET_OK);
    CHECK(config_set(&config, "autosave::dir", "/mine") == CONFIG_SET_OK);
    autosave_configure(&autosave, &config, "/fallback");
    CHECK(autosave.enabled == 0);
    CHECK(autosave.idle_ms == 7000 && autosave.interval_ms == 99000);
    CHECK_TEXT(autosave.directory, "/mine");
    config_free(&config);

    /* A bad value gives the default. */
    config_init(&config);
    CHECK(config_parse(&config, "autosave::idle = 0\nautosave = x\n", 31) == 0);
    autosave_configure(&autosave, &config, NULL);
    CHECK(autosave.enabled == 1 && autosave.idle_ms == 30000);
    config_free(&config);
}


static void
test_idle_and_interval(void)
{
    struct autosave autosave;
    struct subject subject;
    struct file *files[1];
    char recovery[PATH_MAX * 2];
    size_t length = 0;
    char *bytes;
    char original[PATH_MAX];

    fresh(&autosave);
    make_subject(&subject, "doc.txt", "hello\n");
    files[0] = &subject.file;
    recovery_of(&autosave, &subject, recovery);
    helper_path(root, "doc.txt", original, sizeof original);

    /* Nothing modified: nothing to do and nothing to wait for. */
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);
    CHECK(helper_exists(recovery) == 0);

    /* A change: written when the person has been idle for the idle time. */
    helper_now += 1000;
    type(&subject, "more\n");
    autosave_activity(&autosave);
    CHECK(autosave_next_ms(&autosave, files, 1) == 30000);
    helper_now += 29999;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(helper_exists(recovery) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == 1);
    helper_now += 1;
    CHECK(autosave_next_ms(&autosave, files, 1) == 0);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 1);
    CHECK_TEXT(message, "Autosave complete.");
    CHECK(helper_file_is(recovery, "hello\nmore\n", 11));
    /* The file itself is not touched. */
    CHECK(helper_file_is(original, "hello\n", 6));
    CHECK(file_is_modified(&subject.file) != 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);

    /* No new change: no new write, even much later. */
    helper_now += 1000000;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);

    /* A new change is written again after the idle time. */
    type(&subject, "third\n");
    autosave_activity(&autosave);
    helper_now += 30000;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(helper_file_is(recovery, "hello\nmore\nthird\n", 17));

    /* Typing without a pause: the forced interval writes it, counted from
     * the first change which was seen. */
    type(&subject, "x");
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == 30000);
    helper_now += 20000;
    type(&subject, "y");
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == 30000);
    helper_now += 20000;
    type(&subject, "z");
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    /* The idle time is still 30000 away; the interval is 300000 from the
     * first change, and it is the smaller of the two which counts. */
    CHECK(autosave_next_ms(&autosave, files, 1) == 30000);
    {
        int steps;

        for (steps = 0; steps < 14; steps++) {
            helper_now += 20000;
            type(&subject, "k");
            autosave_activity(&autosave);
            if (autosave_poll(&autosave, files, 1, message, sizeof message) ==
                1) {
                break;
            }
        }
        /* The first change was seen at 0; 20 + 20 + 20 + 20 * n seconds. */
        CHECK(steps < 14);
        CHECK(helper_now - 1000000 >= 0);
    }
    bytes = helper_get(recovery, &length);
    CHECK(bytes != NULL && strstr(bytes, "xyzk") != NULL);
    free(bytes);
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);

    /* A save removes the recovery file at the next look. */
    {
        char note[300];

        CHECK(file_save(&subject.file, 0, note, sizeof note) == FILES_OK);
    }
    CHECK(helper_exists(recovery) != 0);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(helper_exists(recovery) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);

    free_subject(&subject);
}


static void
test_interval_exact(void)
{
    struct autosave autosave;
    struct subject subject;
    struct file *files[1];
    char recovery[PATH_MAX * 2];

    fresh(&autosave);
    autosave.idle_ms = 100000;
    autosave.interval_ms = 5000;
    make_subject(&subject, "interval.txt", "a\n");
    files[0] = &subject.file;
    recovery_of(&autosave, &subject, recovery);

    type(&subject, "b");
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == 5000);
    helper_now += 4999;
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == 1);
    helper_now += 1;
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(helper_file_is(recovery, "a\nb", 3));

    /* The forced interval counts from the change which came after. */
    helper_now += 3000;
    type(&subject, "c");
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    helper_now += 4999;
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    helper_now += 1;
    autosave_activity(&autosave);
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(helper_file_is(recovery, "a\nbc", 4));
    free_subject(&subject);
}


static void
test_disabled_and_now(void)
{
    struct autosave autosave;
    struct subject subject;
    struct file *files[1];
    char recovery[PATH_MAX * 2];

    fresh(&autosave);
    make_subject(&subject, "off.txt", "q\n");
    files[0] = &subject.file;
    recovery_of(&autosave, &subject, recovery);
    autosave.enabled = 0;
    type(&subject, "w");
    helper_now += 10000000;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);
    CHECK(helper_exists(recovery) == 0);
    /* Writing at once works whatever the setting and the time. */
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == 1);
    CHECK_TEXT(message, "Autosave complete.");
    CHECK(helper_file_is(recovery, "q\nw", 3));
    /* An unmodified buffer is not written; its recovery file goes. */
    {
        char note[300];

        CHECK(file_save(&subject.file, 0, note, sizeof note) == FILES_OK);
    }
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(helper_exists(recovery) == 0);
    free_subject(&subject);
}


static void
test_discard(void)
{
    struct autosave autosave;
    struct subject first;
    struct subject second;
    struct file *files[2];
    char path_first[PATH_MAX * 2];
    char path_second[PATH_MAX * 2];

    fresh(&autosave);
    make_subject(&first, "one.txt", "1\n");
    make_subject(&second, "two.txt", "2\n");
    files[0] = &first.file;
    files[1] = &second.file;
    recovery_of(&autosave, &first, path_first);
    recovery_of(&autosave, &second, path_second);
    type(&first, "a");
    type(&second, "b");
    CHECK(autosave_now(&autosave, files, 2, message, sizeof message) == 2);
    CHECK(helper_exists(path_first) != 0 && helper_exists(path_second) != 0);
    autosave_discard(&autosave, &first.file);
    CHECK(helper_exists(path_first) == 0 && helper_exists(path_second) != 0);
    /* Discarding twice, or a file which was never seen, does no harm. */
    autosave_discard(&autosave, &first.file);
    {
        struct subject third;

        make_subject(&third, "three.txt", "3\n");
        autosave_discard(&autosave, &third.file);
        free_subject(&third);
    }
    /* The discarded file is written again only after a new change. */
    CHECK(autosave_poll(&autosave, files, 2, message, sizeof message) == 0);
    helper_now += 1000000;
    CHECK(autosave_poll(&autosave, files, 2, message, sizeof message) == 0);
    CHECK(helper_exists(path_first) == 0);
    type(&first, "c");
    CHECK(autosave_poll(&autosave, files, 2, message, sizeof message) == 1);
    CHECK(helper_exists(path_first) != 0);
    autosave_discard_all(&autosave);
    CHECK(helper_exists(path_first) == 0 && helper_exists(path_second) == 0);
    free_subject(&first);
    free_subject(&second);
}


static void
test_failures(void)
{
    struct autosave autosave;
    struct subject subject;
    struct file *files[1];
    char recovery[PATH_MAX * 2];
    char blocked[PATH_MAX];
    char own[PATH_MAX];
    enum helper_call kind;

    fresh(&autosave);
    helper_path(root, "failrec", own, sizeof own);
    snprintf(autosave.directory, sizeof autosave.directory, "%s", own);
    make_subject(&subject, "fail.txt", "z\n");
    files[0] = &subject.file;
    recovery_of(&autosave, &subject, recovery);
    type(&subject, "1");
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(helper_file_is(recovery, "z\n1", 3));

    /* A failing system call keeps the old recovery file whole. */
    type(&subject, "2");
    for (kind = HELPER_WRITE; kind < HELPER_CALLS; kind++) {
        helper_ops_start();
        helper_fail_at[kind] = 1;
        CHECK(autosave_now(&autosave, files, 1, message, sizeof message) ==
              -1);
        CHECK(strstr(message, "Autosave failed") != NULL);
        CHECK(strstr(message, "Input/output error") != NULL);
        CHECK(helper_file_is(recovery, "z\n1", 3));
        CHECK(helper_count_entries(own) == 1);
    }
    helper_ops_stop();

    /* After a failure the next try waits, and the time to wait says so. */
    helper_now += 1000000;
    autosave_activity(&autosave);
    helper_now += 40000;
    helper_ops_start();
    helper_fail_at[HELPER_RENAME] = 1;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == -1);
    CHECK(helper_calls[HELPER_RENAME] == 1);
    CHECK(autosave_next_ms(&autosave, files, 1) == AUTOSAVE_RETRY_MS);
    helper_now += AUTOSAVE_RETRY_MS - 1;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(helper_calls[HELPER_RENAME] == 1);
    CHECK(autosave_next_ms(&autosave, files, 1) == 1);
    helper_ops_stop();
    helper_now += 1;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(helper_file_is(recovery, "z\n12", 4));
    free_subject(&subject);

    /* A directory which cannot be made: an error, never a crash. */
    helper_path(root, "blocked", blocked, sizeof blocked);
    CHECK(helper_put(blocked, "x", 1) == 0);
    helper_path(blocked, "sub", autosave.directory,
                sizeof autosave.directory);
    make_subject(&subject, "fail2.txt", "z\n");
    files[0] = &subject.file;
    type(&subject, "1");
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == -1);
    CHECK(strstr(message, "Autosave failed") != NULL);
    free_subject(&subject);

    /* No directory at all. */
    autosave.directory[0] = '\0';
    make_subject(&subject, "fail3.txt", "z\n");
    files[0] = &subject.file;
    type(&subject, "1");
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == -1);
    CHECK(strstr(message, "no recovery directory") != NULL);
    /* The idle hook does nothing without a directory, and waits for
     * nothing. */
    helper_now += 10000000;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);
    free_subject(&subject);
}


static void
test_unnamed_and_many(void)
{
    struct autosave autosave;
    struct subject subjects[AUTOSAVE_FILES + 2];
    struct file *files[AUTOSAVE_FILES + 2];
    struct buffer *buffer = buffer_new();
    struct file file;
    struct file *one[1];
    char path[PATH_MAX * 2];
    size_t i;
    char name[32];

    /* A buffer with no file name is written as unnamed-N. */
    fresh(&autosave);
    file_init(&file, buffer);
    one[0] = &file;
    CHECK(buffer_insert(buffer, 0, 0, "text", 4) == 0);
    CHECK(autosave_now(&autosave, one, 1, message, sizeof message) == 1);
    snprintf(path, sizeof path, "%s/unnamed-0.asv", directory);
    CHECK(helper_file_is(path, "text", 4));
    {
        /* A second one has a name of its own. */
        struct buffer *second = buffer_new();
        struct file other;
        struct file *both[2];
        char path_two[PATH_MAX * 2];

        file_init(&other, second);
        both[0] = &file;
        both[1] = &other;
        CHECK(buffer_insert(second, 0, 0, "other", 5) == 0);
        CHECK(autosave_now(&autosave, both, 2, message, sizeof message) == 2);
        snprintf(path_two, sizeof path_two, "%s/unnamed-1.asv", directory);
        CHECK(helper_file_is(path, "text", 4));
        CHECK(helper_file_is(path_two, "other", 5));
        file_release(&other);
        buffer_free(second);
    }
    autosave_discard_all(&autosave);
    CHECK(helper_exists(path) == 0);
    file_release(&file);
    buffer_free(buffer);

    /* More files than entries: the extra ones are left alone. */
    fresh(&autosave);
    for (i = 0; i < AUTOSAVE_FILES + 2; i++) {
        snprintf(name, sizeof name, "many%zu.txt", i);
        make_subject(&subjects[i], name, "m\n");
        type(&subjects[i], "x");
        files[i] = &subjects[i].file;
    }
    CHECK(autosave_now(&autosave, files, AUTOSAVE_FILES + 2, message,
                       sizeof message) == AUTOSAVE_FILES);
    autosave_discard_all(&autosave);
    for (i = 0; i < AUTOSAVE_FILES + 2; i++) {
        free_subject(&subjects[i]);
    }
}


static void
set_mtime(const char *path, long seconds)
{
    struct timespec times[2];

    times[0].tv_sec = seconds;
    times[0].tv_nsec = 0;
    times[1].tv_sec = seconds;
    times[1].tv_nsec = 0;
    CHECK(utimensat(AT_FDCWD, path, times, 0) == 0);
}


static void
test_recover(void)
{
    struct autosave autosave;
    struct subject subject;
    struct subject again;
    struct file *files[1];
    char recovery[PATH_MAX * 2];
    char found[PATH_MAX * 2];
    char original[PATH_MAX];
    char *bytes;
    size_t length = 0;

    fresh(&autosave);
    make_subject(&subject, "crash.txt", "saved\n");
    files[0] = &subject.file;
    recovery_of(&autosave, &subject, recovery);
    helper_path(root, "crash.txt", original, sizeof original);

    CHECK(autosave_pending(&autosave, original, found, sizeof found) == 0);
    type(&subject, "unsaved work\n");
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == 1);
    CHECK(autosave_pending(&autosave, original, found, sizeof found) == 1);
    CHECK_TEXT(found, recovery);

    /* A recovery file older than the file is stale: a save replaced it. */
    set_mtime(original, 2000);
    set_mtime(recovery, 1000);
    CHECK(autosave_pending(&autosave, original, found, sizeof found) == 0);
    set_mtime(recovery, 2000);
    CHECK(autosave_pending(&autosave, original, found, sizeof found) == 1);
    set_mtime(recovery, 3000);
    CHECK(autosave_pending(&autosave, original, found, sizeof found) == 1);
    /* A file which is gone is no reason to forget the recovery file. */
    CHECK(autosave_pending(&autosave, original, found, 4) == 0);
    free_subject(&subject);

    /* The next start: a fresh autosave finds it and recovers the text, which
     * is then modified, and which is not written again at once. */
    fresh(&autosave);
    make_subject(&again, "crash.txt", NULL);
    CHECK(file_is_modified(&again.file) == 0);
    CHECK(autosave_recover(&autosave, &again.file, message, sizeof message) ==
          0);
    CHECK(message[0] == '\0');
    bytes = buffer_to_bytes(again.buffer, &length);
    CHECK(bytes != NULL && length == 19);
    CHECK(bytes != NULL && memcmp(bytes, "saved\nunsaved work\n", 19) == 0);
    free(bytes);
    CHECK(file_is_modified(&again.file) != 0);
    files[0] = &again.file;
    helper_now += 10000000;
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(autosave_next_ms(&autosave, files, 1) == -1);
    /* A save and the next look remove the recovery file. */
    {
        char note[300];

        CHECK(file_save(&again.file, 0, note, sizeof note) == FILES_OK);
    }
    CHECK(autosave_poll(&autosave, files, 1, message, sizeof message) == 0);
    CHECK(helper_exists(recovery) == 0);
    CHECK(helper_file_is(original, "saved\nunsaved work\n", 19));

    /* No recovery file: recovering fails with a sentence. */
    CHECK(autosave_recover(&autosave, &again.file, message, sizeof message) !=
          0);
    CHECK(strstr(message, "cannot be read") != NULL);
    CHECK(autosave_drop_pending(&autosave, original) != 0);
    free_subject(&again);

    /* The person says no: the recovery file is removed. */
    fresh(&autosave);
    make_subject(&subject, "crash2.txt", "a\n");
    files[0] = &subject.file;
    type(&subject, "b");
    CHECK(autosave_now(&autosave, files, 1, message, sizeof message) == 1);
    recovery_of(&autosave, &subject, recovery);
    helper_path(root, "crash2.txt", original, sizeof original);
    CHECK(autosave_drop_pending(&autosave, original) == 0);
    CHECK(helper_exists(recovery) == 0);
    free_subject(&subject);

    /* A file with no name cannot be recovered. */
    {
        struct buffer *buffer = buffer_new();
        struct file file;

        file_init(&file, buffer);
        CHECK(autosave_recover(&autosave, &file, message, sizeof message) !=
              0);
        file_release(&file);
        buffer_free(buffer);
    }
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "basv") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "recovery", directory, sizeof directory);
    test_names();
    test_settings();
    test_idle_and_interval();
    test_interval_exact();
    test_disabled_and_now();
    test_discard();
    test_failures();
    test_unnamed_and_many();
    test_recover();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_autosave: %d checks failed\n", failures);

        return 1;
    }
    printf("test_autosave: all checks passed\n");

    return 0;
}
