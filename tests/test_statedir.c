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
 * Unit test of the state directory: the place (override, home, fallback), the
 * hash, the record of a file (every item, collisions, changed files, bad
 * lines, modes, atomic failures), the sessions of projects, the histories
 * merged under a lock, the scrap, pruning (age, bounded work, the cursor), a
 * hundred thousand records, and a model test of random operations of two
 * "processes" on several files and projects.  No display is needed; nothing
 * waits, nothing depends on the clock (the times are numbers of the test) and
 * the random numbers come from fixed seeds.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "session_helpers.h"
#include "statedir.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <sys/file.h>

static char root[PATH_MAX];
static char reported[4096];
static int report_count;


static void
collect(void *context, const char *text)
{
    LMSB_UNUSED(context);
    report_count++;
    if (strlen(reported) + strlen(text) + 2 < sizeof reported) {
        strcat(reported, text);
        strcat(reported, "\n");
    }
}


/* A descriptor on a fresh directory below the root. */
static void
fresh(struct statedir *sd, const char *name)
{
    char path[PATH_MAX];

    helper_path(root, name, path, sizeof path);
    statedir_init(sd);
    CHECK(statedir_locate(sd, path, NULL, NULL) == 0);
    sd->report = collect;
    reported[0] = '\0';
    report_count = 0;
}


/* A file which does not exist yet, below a directory which is reached by a
 * symbolic link, has the canonical name of the file in the real directory. */
static void
test_canonical_link(void)
{
    char real[PATH_MAX];
    char link[PATH_MAX];
    char asked[PATH_MAX];
    char same[PATH_MAX];
    char got[PATH_MAX];
    char wanted[PATH_MAX];

    helper_path(root, "realdir", real, sizeof real);
    helper_path(root, "linkdir", link, sizeof link);
    CHECK(mkdir(real, 0755) == 0);
    CHECK(symlink("realdir", link) == 0);
    helper_path(root, "linkdir/newfile", asked, sizeof asked);
    helper_path(root, "realdir/newfile", same, sizeof same);
    statedir_canonical(asked, got, sizeof got);
    statedir_canonical(same, wanted, sizeof wanted);
    CHECK_TEXT(got, wanted);
    CHECK(strstr(got, "linkdir") == NULL);
}


static unsigned long long
constant_hash(const char *text)
{
    LMSB_UNUSED(text);

    return 0x1234567890abcdefULL;
}


static int
mode_of(const char *path)
{
    struct stat info;

    if (stat(path, &info) != 0) {
        return -1;
    }

    return conv_int(info.st_mode & 0777);
}


/* The name of the record file of a canonical path; "level" 0 is the root of
 * the files, 1 the directory of the bucket and 2 the file. */
static void
record_name(const struct statedir *sd, const char *canonical, int level,
            char *name, size_t size)
{
    unsigned long long hash = sd->hash(canonical);
    int length;

    if (level == 0) {
        length = snprintf(name, size, "%s/files", sd->root);
    } else if (level == 1) {
        length = snprintf(name, size, "%s/files/%02x", sd->root,
                          conv_uint(conv_i64(hash >> 56)));
    } else {
        length = snprintf(name, size, "%s/files/%02x/%016llx", sd->root,
                          conv_uint(conv_i64(hash >> 56)), hash);
    }

    if (length < 0 || conv_size(length) >= size) {
        name[0] = '\0';
    }
}


/* A file which exists, so that its path is real. */
static void
make_file(const char *name, const char *text, char *path, size_t size)
{
    helper_path(root, name, path, size);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


static void
test_locate(void)
{
    struct statedir sd;

    statedir_init(&sd);
    CHECK(statedir_locate(&sd, "/over", "/home/x", "/conf") == 0);
    CHECK_TEXT(sd.root, "/over");
    CHECK(sd.note[0] == '\0');
    CHECK(statedir_locate(&sd, "", "/home/x", "/conf") == 0);
    CHECK_TEXT(sd.root, "/home/x/.lms-b");
    CHECK(statedir_locate(&sd, NULL, "/home/x/", "/conf") == 0);
    CHECK_TEXT(sd.root, "/home/x/.lms-b");
    CHECK(statedir_locate(&sd, NULL, "/", "/conf") == 0);
    CHECK_TEXT(sd.root, "/.lms-b");

    /* With no HOME the directory of the configuration is used, and it is
     * said. */
    CHECK(statedir_locate(&sd, NULL, NULL, "/conf/b") == 0);
    CHECK_TEXT(sd.root, "/conf/b/state");
    CHECK(strstr(sd.note, "HOME is not set") != NULL);
    CHECK(strstr(sd.note, "/conf/b/state") != NULL);
    CHECK(statedir_locate(&sd, NULL, "", "") != 0);
    CHECK(statedir_locate(&sd, NULL, NULL, NULL) != 0);
    CHECK(sd.root[0] == '\0');
}


static void
test_hash(void)
{
    CHECK(statedir_hash("") == 14695981039346656037ULL);
    CHECK(statedir_hash("a") == 0xaf63dc4c8601ec8cULL);
    CHECK(statedir_hash("foobar") == 0x85944171f73967e8ULL);
    CHECK(statedir_hash("/a") != statedir_hash("/b"));
}


static void
test_record_text(void)
{
    struct statedir_record record;
    struct statedir_record back;
    size_t length = 0;
    char *text;
    const char *source;
    int first = -1;

    statedir_record_init(&record, "/x/y z.c");
    CHECK(record.line == 1 && record.column == 1 && record.top_line == 1);
    record.line = 7;
    record.column = 3;
    record.top_line = 2;
    record.top_column = 5;
    record.used = 1796280617;
    record.has_stat = 1;
    record.size = 4120;
    record.modified = 1796280000;
    record.marks[0].number = 5;
    record.marks[0].line = 2;
    record.marks[0].column = 4;
    record.marks[1].number = 12;
    record.marks[1].line = 40;
    record.marks[1].column = 1;
    record.mark_count = 2;
    text = statedir_record_text(&record, &length);
    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    CHECK_TEXT(text, "[record]\nversion=1\npath=\"/x/y z.c\"\ncursor=7,3\n"
               "top=2,5\nused=1796280617\nsize=4120\nmtime=1796280000\n"
               "bookmark=5 at=2,4\nbookmark=12 at=40,1\n");
    CHECK(statedir_record_parse(&back, text, length, &first) == 0);
    CHECK(first == 0);
    CHECK_TEXT(back.path, "/x/y z.c");
    CHECK(back.line == 7 && back.column == 3 && back.top_line == 2 &&
          back.top_column == 5);
    CHECK(back.used == 1796280617 && back.has_stat == 1 &&
          back.size == 4120 && back.modified == 1796280000);
    CHECK(back.mark_count == 2 && back.marks[1].number == 12 &&
          back.marks[1].line == 40);
    free(text);

    /* Odd bytes in the path go as escapes and come back. */
    statedir_record_init(&record, "/x/\"q\\\n\x01\xe9.c");
    text = statedir_record_text(&record, &length);
    CHECK(text != NULL && strstr(text, "\n") != NULL);
    CHECK(text != NULL && strchr(text, '\xe9') == NULL);
    CHECK(text != NULL &&
          statedir_record_parse(&back, text, length, &first) == 0);
    CHECK_TEXT(back.path, "/x/\"q\\\n\x01\xe9.c");
    free(text);

    /* Bad lines are counted, unknown lines are kept, a bad path is bad. */
    source = "[record]\nversion=1\npath=\"/a\"\ncursor=0,3\ntop=4\n"
        "used=x\nsize=5\nbookmark=100 at=1,1\nbookmark=3 at=2,2\nfuture=1\n"
        "nonsense\n";
    CHECK(statedir_record_parse(&back, source, strlen(source), &first) == 0);
    CHECK(first == 4);
    CHECK(back.line == 1 && back.column == 1 && back.top_line == 1);
    CHECK(back.mark_count == 1 && back.marks[0].number == 3);
    CHECK(back.has_stat == 1 && back.size == 5);
    CHECK_TEXT(back.extra, "future=1\n");
    source = "[record]\nversion=1\ncursor=1,1\n";
    CHECK(statedir_record_parse(&back, source, strlen(source), &first) != 0);
    source = "[record]\npath=\"relative\"\n";
    CHECK(statedir_record_parse(&back, source, strlen(source), &first) != 0);
    source = "[record]\npath=\"/a\\x00b\"\n";
    CHECK(statedir_record_parse(&back, source, strlen(source), &first) != 0);
}


static void
test_record_files(void)
{
    struct statedir sd;
    struct statedir_record record;
    struct statedir_record back;
    char message[PATH_MAX * 2];
    char file[PATH_MAX];
    char path[PATH_MAX];
    char canonical[PATH_MAX];
    char name[PATH_MAX];

    fresh(&sd, "rec");
    make_file("data.txt", "one\ntwo\n", file, sizeof file);
    statedir_canonical(file, canonical, sizeof canonical);

    /* There is no record before the first put, and no directory is made by
     * looking. */
    CHECK(statedir_record_get(&sd, file, &back, message, sizeof message) ==
          STATEDIR_MISSING);
    CHECK(helper_exists(sd.root) == 0);

    statedir_record_init(&record, file);
    record.line = 2;
    record.column = 4;
    record.top_line = 2;
    record.used = 100;
    statedir_record_stat(&record);
    CHECK(record.has_stat == 1 && record.size == 8);
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_OK);
    CHECK_TEXT(record.path, canonical);
    CHECK(statedir_record_get(&sd, file, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK_TEXT(back.path, canonical);
    CHECK(back.line == 2 && back.column == 4 && back.top_line == 2);
    CHECK(back.used == 100 && back.size == 8);
    CHECK(statedir_record_changed(&back) == 0);

    /* The path may be given by a link or with a dot. */
    helper_path(root, "link.txt", path, sizeof path);
    CHECK(symlink(file, path) == 0);
    CHECK(statedir_record_get(&sd, path, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK_TEXT(back.path, canonical);

    /* The modes: files 0600, directories 0700. */
    CHECK(mode_of(sd.root) == 0700);
    record_name(&sd, canonical, 0, name, sizeof name);
    CHECK(mode_of(name) == 0700);
    record_name(&sd, canonical, 1, name, sizeof name);
    CHECK(mode_of(name) == 0700);
    record_name(&sd, canonical, 2, name, sizeof name);
    CHECK(mode_of(name) == 0600);

    /* A change of the file is seen: size, time, and a file which is gone. */
    CHECK(helper_put(file, "one\ntwo\nthree\n", 14) == 0);
    CHECK(statedir_record_changed(&back) == 1);
    back.size = 14;
    {
        struct stat info;

        CHECK(stat(file, &info) == 0);
        back.modified = conv_ll(info.st_mtime);
    }
    CHECK(statedir_record_changed(&back) == 0);
    back.modified += 5;
    CHECK(statedir_record_changed(&back) == 1);
    back.modified -= 5;
    CHECK(unlink(file) == 0);
    CHECK(statedir_record_changed(&back) == 1);
    back.has_stat = 0;
    CHECK(statedir_record_changed(&back) == 0);

    /* The record stays when the file is gone (it may be on a disk which
     * is not there), and a new put replaces it. */
    CHECK(statedir_record_get(&sd, canonical, &back, message,
                              sizeof message) == STATEDIR_OK);
    back.line = 9;
    CHECK(statedir_record_put(&sd, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_record_get(&sd, canonical, &back, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(back.line == 9);

    /* A bad line in the file is reported and the rest is used. */
    record_name(&sd, canonical, 2, name, sizeof name);
    {
        char text[PATH_MAX + 200];

        snprintf(text, sizeof text,
                 "[record]\nversion=1\npath=\"%s\"\ncursor=zz\ntop=3,3\n",
                 canonical);
        CHECK(helper_put(name, text, strlen(text)) == 0);
    }
    CHECK(statedir_record_get(&sd, canonical, &back, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(back.line == 1 && back.top_line == 3);
    CHECK(report_count == 1 && strstr(reported, "line 4") != NULL);
}


static void
test_collisions(void)
{
    struct statedir sd;
    struct statedir_record record;
    struct statedir_record back;
    char message[PATH_MAX * 2];
    char path[PATH_MAX];
    char name[32];
    int i;

    fresh(&sd, "coll");
    sd.hash = constant_hash;
    for (i = 0; i < STATEDIR_SLOTS; i++) {
        snprintf(name, sizeof name, "c%d.txt", i);
        make_file(name, "x", path, sizeof path);
        statedir_record_init(&record, path);
        record.line = conv_ulong(i) + 10;
        CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
              STATEDIR_OK);
    }
    for (i = 0; i < STATEDIR_SLOTS; i++) {
        snprintf(name, sizeof name, "c%d.txt", i);
        helper_path(root, name, path, sizeof path);
        CHECK(statedir_record_get(&sd, path, &back, message,
                                  sizeof message) == STATEDIR_OK);
        CHECK(back.line == conv_ulong(i) + 10);
    }

    /* One more has no slot. */
    make_file("c9.txt", "x", path, sizeof path);
    CHECK(statedir_record_get(&sd, path, &back, message, sizeof message) ==
          STATEDIR_ERROR);
    CHECK(strstr(message, "too many") != NULL);
    statedir_record_init(&record, path);
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_ERROR);

    /* A put replaces the record of the same path in its own slot. */
    helper_path(root, "c3.txt", path, sizeof path);
    CHECK(statedir_record_get(&sd, path, &record, message, sizeof message) ==
          STATEDIR_OK);
    record.line = 99;
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_OK);
    helper_path(root, "c4.txt", path, sizeof path);
    CHECK(statedir_record_get(&sd, path, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(back.line == 14);
    helper_path(root, "c3.txt", path, sizeof path);
    CHECK(statedir_record_get(&sd, path, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(back.line == 99);
}


static void
test_record_failures(void)
{
    struct statedir sd;
    struct statedir_record record;
    struct statedir_record back;
    char message[PATH_MAX * 2];
    char file[PATH_MAX];
    char bucket[PATH_MAX];
    char canonical[PATH_MAX];
    enum helper_call kind;

    fresh(&sd, "fail");
    make_file("f.txt", "x", file, sizeof file);
    statedir_canonical(file, canonical, sizeof canonical);
    statedir_record_init(&record, file);
    record.line = 3;
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_OK);
    record_name(&sd, canonical, 1, bucket, sizeof bucket);
    record.line = 4;
    for (kind = HELPER_WRITE; kind < HELPER_CALLS; kind++) {
        helper_ops_start();
        helper_fail_at[kind] = 1;
        CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
              STATEDIR_ERROR);
        CHECK(strstr(message, "Input/output error") != NULL);
        helper_ops_stop();
        CHECK(statedir_record_get(&sd, file, &back, message,
                                  sizeof message) == STATEDIR_OK);
        CHECK(back.line == 3);
        CHECK(helper_count_entries(bucket) == 1);
    }
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_record_get(&sd, file, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(back.line == 4);

    /* A root which cannot be made (below a file) is an error with a
     * message. */
    helper_path(file, "below", sd.root, sizeof sd.root);
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_ERROR);
    CHECK(message[0] != '\0');
    sd.root[0] = '\0';
    CHECK(statedir_record_get(&sd, file, &back, message, sizeof message) ==
          STATEDIR_MISSING);
    CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
          STATEDIR_ERROR);
}


static void
test_sessions(void)
{
    struct statedir sd;
    struct session_state state;
    struct session_state back;
    char message[PATH_MAX * 2];
    char path[PATH_MAX];
    char path2[PATH_MAX];
    char *text;
    size_t length = 0;
    const char *lines[2] = { "split 0.5", "window 1" };

    fresh(&sd, "sess");
    state_init(&state);
    CHECK(state_set_project(&state, "/home/me/proj") == 0);
    CHECK(state_file_note(&state, "/home/me/proj/b.c", 9, 1, 7, 3) == 0);
    CHECK(state_file_note(&state, "/home/me/proj/a.c", 5, 2, 4, 4) == 0);
    CHECK(state_file_note(&state, "/other/c.txt", 1, 1, 1, 1) == 0);
    CHECK(state_last_set(&state, "/home/me/proj/a.c", 4, 4) == 0);
    CHECK(state_mark_set(&state, 3, "/home/me/proj/a.c", 2, 2) == 0);
    CHECK(state_history_add(&state, "edit", "x") == 0);
    CHECK(state_search_set(&state, "p", "r", 1, 1, 0, 0) == 0);
    CHECK(state_scrap_set(&state, "line", "abc\n", 4) == 0);
    CHECK(state_section_set(&state, "windows", lines, 2) == 0);
    CHECK(statedir_session_save(&sd, &state, 500, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(state.saved == 500);

    CHECK(statedir_session_path(&sd, "/home/me/proj", path, sizeof path) ==
          0);
    text = helper_get(path, &length);
    CHECK(text != NULL);
    if (text != NULL) {
        /* The session holds the paths, the layout and the last place; the
         * places of the files, the marks, the histories, the search
         * settings and the scrap are elsewhere. */
        CHECK(strstr(text, "project=\"/home/me/proj\"") != NULL);
        CHECK(strstr(text, "file=\"/other/c.txt\"\nfile=\"a.c\"\nfile=\"b.c\"")
              != NULL);
        CHECK(strstr(text, "top=") == NULL);
        CHECK(strstr(text, "cursor=") == NULL);
        CHECK(strstr(text, "bookmark=") == NULL);
        CHECK(strstr(text, "[history]") == NULL);
        CHECK(strstr(text, "[scrap]") == NULL);
        CHECK(strstr(text, "[search]") == NULL);
        CHECK(strstr(text, "last=\"a.c\" at=4,4") != NULL);
        CHECK(strstr(text, "[windows]\nsplit 0.5\nwindow 1\n") != NULL);
        free(text);
    }
    CHECK(mode_of(path) == 0600);

    state_init(&back);
    CHECK(state_set_project(&back, "/home/me/proj") == 0);
    CHECK(statedir_session_load(&sd, "/home/me/proj", &back, message,
                                sizeof message) == STATEDIR_OK);
    CHECK(back.file_count == 3);
    CHECK_TEXT(back.files[0].path, "/other/c.txt");
    CHECK_TEXT(back.files[1].path, "/home/me/proj/a.c");
    CHECK_TEXT(back.files[2].path, "/home/me/proj/b.c");
    CHECK(back.files[1].line == 1 && back.files[1].top_line == 1);
    CHECK(back.has_last == 1 && back.last_line == 4);
    CHECK(back.mark_count == 0 && back.history_count == 0 &&
          back.has_scrap == 0 && back.has_search == 0);
    CHECK(state_section_get(&back, "windows") != NULL);
    CHECK(state_section_get(&back, "windows")->lines.count == 2);
    state_free(&back);

    /* Another project has a session of its own; a project without one is
     * missing. */
    CHECK(state_set_project(&state, "/home/me/other") == 0);
    state_file_drop(&state, "/home/me/proj/a.c");
    CHECK(statedir_session_save(&sd, &state, 600, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_session_path(&sd, "/home/me/other", path2,
                                sizeof path2) == 0);
    CHECK(strcmp(path, path2) != 0);
    state_init(&back);
    CHECK(statedir_session_load(&sd, "/home/me/none", &back, message,
                                sizeof message) == STATEDIR_MISSING);
    CHECK(statedir_session_load(&sd, "/home/me/proj", &back, message,
                                sizeof message) == STATEDIR_OK);
    CHECK(back.file_count == 3);
    state_free(&back);

    /* A project without a name cannot be saved. */
    state_free(&state);
    state_init(&state);
    CHECK(statedir_session_save(&sd, &state, 1, message, sizeof message) ==
          STATEDIR_ERROR);
    state_free(&state);
}


static void
test_session_variants(void)
{
    struct statedir sd;
    struct session_state state;
    struct session_state back;
    char message[PATH_MAX * 2];
    char path[PATH_MAX];
    const char *text;
    int i;

    /* Projects with the same hash have a file each. */
    fresh(&sd, "sess2");
    sd.hash = constant_hash;
    state_init(&state);
    CHECK(state_set_project(&state, "/p/one") == 0);
    CHECK(state_file_note(&state, "/p/one/a", 1, 1, 1, 1) == 0);
    CHECK(statedir_session_save(&sd, &state, 1, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(state_set_project(&state, "/p/two") == 0);
    state_file_drop(&state, "/p/one/a");
    CHECK(state_file_note(&state, "/p/two/b", 1, 1, 1, 1) == 0);
    CHECK(statedir_session_save(&sd, &state, 2, message, sizeof message) ==
          STATEDIR_OK);
    state_init(&back);
    CHECK(state_set_project(&back, "/p/one") == 0);
    CHECK(statedir_session_load(&sd, "/p/one", &back, message,
                                sizeof message) == STATEDIR_OK);
    CHECK(back.file_count == 1 && strcmp(back.files[0].path, "/p/one/a") == 0);
    state_free(&back);
    state_init(&back);
    CHECK(state_set_project(&back, "/p/two") == 0);
    CHECK(statedir_session_load(&sd, "/p/two", &back, message,
                                sizeof message) == STATEDIR_OK);
    CHECK(back.file_count == 1 && strcmp(back.files[0].path, "/p/two/b") == 0);
    state_free(&back);
    state_free(&state);

    /* Eight projects with one hash fit, the ninth does not. */
    fresh(&sd, "sess5");
    sd.hash = constant_hash;
    for (i = 0; i < STATEDIR_SLOTS + 1; i++) {
        char name[32];

        snprintf(name, sizeof name, "/p/many%d", i);
        state_init(&state);
        CHECK(state_set_project(&state, name) == 0);
        CHECK(statedir_session_save(&sd, &state, 1, message,
                                    sizeof message) ==
              (i < STATEDIR_SLOTS ? STATEDIR_OK : STATEDIR_ERROR));
        state_free(&state);
    }
    CHECK(strstr(message, "too many") != NULL);
    for (i = 0; i < STATEDIR_SLOTS; i++) {
        char name[32];

        snprintf(name, sizeof name, "/p/many%d", i);
        state_init(&back);
        CHECK(state_set_project(&back, name) == 0);
        CHECK(statedir_session_load(&sd, name, &back, message,
                                    sizeof message) == STATEDIR_OK);
        state_free(&back);
    }

    /* A newer version is not read; it is moved aside (kept whole) with a
     * message, and the next save writes a good file. */
    fresh(&sd, "sess3");
    state_init(&state);
    CHECK(state_set_project(&state, "/q") == 0);
    CHECK(statedir_session_save(&sd, &state, 1, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_session_path(&sd, "/q", path, sizeof path) == 0);
    text = "[session]\nversion=2\nproject=\"/q\"\n[files]\nfile=\"/q/a\"\n";
    CHECK(helper_put(path, text, strlen(text)) == 0);
    state_init(&back);
    CHECK(state_set_project(&back, "/q") == 0);
    CHECK(statedir_session_load(&sd, "/q", &back, message, sizeof message) ==
          STATEDIR_MISSING);
    CHECK(strstr(reported, "newer version") != NULL);
    CHECK(strstr(reported, ".newer") != NULL);
    CHECK(back.newer == 0 && back.file_count == 0);
    CHECK(helper_exists(path) == 0);
    {
        char aside[PATH_MAX + 32];

        snprintf(aside, sizeof aside, "%s.newer", path);
        CHECK(helper_file_is(aside, text, strlen(text)));
    }
    CHECK(statedir_session_save(&sd, &back, 2, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(helper_exists(path) != 0);
    state_free(&back);
    state_free(&state);

    /* A file which is not a state file at all is moved aside the same way;
     * a second one gets the next name. */
    fresh(&sd, "sess3b");
    state_init(&state);
    CHECK(state_set_project(&state, "/q") == 0);
    CHECK(statedir_session_save(&sd, &state, 1, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_session_path(&sd, "/q", path, sizeof path) == 0);
    CHECK(helper_put(path, "[session]\nproject=\"/q\"\nbin\0ary\n", 31) == 0);
    state_init(&back);
    CHECK(state_set_project(&back, "/q") == 0);
    CHECK(statedir_session_load(&sd, "/q", &back, message, sizeof message) ==
          STATEDIR_MISSING);
    CHECK(strstr(reported, "is not a state file") != NULL);
    CHECK(helper_exists(path) == 0);
    {
        char aside[PATH_MAX + 32];

        snprintf(aside, sizeof aside, "%s.bad", path);
        CHECK(helper_file_is(aside, "[session]\nproject=\"/q\"\nbin\0ary\n",
                             31));
        CHECK(helper_put(path, "[session]\nproject=\"/q\"\nbin\0ary\n", 31) ==
              0);
        reported[0] = '\0';
        CHECK(statedir_session_load(&sd, "/q", &back, message,
                                    sizeof message) == STATEDIR_MISSING);
        CHECK(strstr(reported, ".bad.1") != NULL);
        snprintf(aside, sizeof aside, "%s.bad.1", path);
        CHECK(helper_exists(aside) != 0);
    }
    state_free(&back);
    state_free(&state);

    /* A bad line is reported with its number and the rest is read. */
    fresh(&sd, "sess4");
    state_init(&state);
    CHECK(state_set_project(&state, "/r") == 0);
    CHECK(statedir_session_save(&sd, &state, 1, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_session_path(&sd, "/r", path, sizeof path) == 0);
    text = "[session]\nversion=1\nproject=\"/r\"\n[files]\nfile=\n"
        "file=\"/r/ok\"\n";
    CHECK(helper_put(path, text, strlen(text)) == 0);
    state_init(&back);
    CHECK(state_set_project(&back, "/r") == 0);
    CHECK(statedir_session_load(&sd, "/r", &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(back.file_count == 1);
    CHECK(report_count == 1 && strstr(reported, "line 5") != NULL);
    state_free(&back);
    state_free(&state);
}


static void
test_global(void)
{
    struct statedir sd;
    struct session_state one;
    struct session_state two;
    struct session_state back;
    const struct state_list *list;
    char message[PATH_MAX * 2];
    char path[PATH_MAX];
    int lock;
    int i;

    fresh(&sd, "glob");
    sd.history_lines = 5;
    state_init(&one);
    state_init(&two);
    CHECK(state_history_add(&one, "search", "alpha") == 0);
    CHECK(state_history_add(&one, "search", "beta") == 0);
    CHECK(state_history_add(&two, "search", "gamma") == 0);
    CHECK(state_history_add(&two, "edit", "x.c") == 0);
    CHECK(state_search_set(&one, "pat", "rep", 1, 0, 1, 0) == 0);
    CHECK(state_scrap_set(&one, "line", "scrap text\n", 11) == 0);

    /* Two writers, one after the other: nothing is lost. */
    CHECK(statedir_global_save(&sd, &one, 1, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(statedir_global_save(&sd, &two, 2, message, sizeof message) ==
          STATEDIR_OK);
    state_init(&back);
    CHECK(statedir_global_load(&sd, &back, message, sizeof message) ==
          STATEDIR_OK);
    list = state_history_get(&back, "search");
    CHECK(list != NULL && list->count == 3);
    CHECK(list != NULL && strcmp(list->items[0], "alpha") == 0 &&
          strcmp(list->items[1], "beta") == 0 &&
          strcmp(list->items[2], "gamma") == 0);
    list = state_history_get(&back, "edit");
    CHECK(list != NULL && list->count == 1);
    CHECK(back.has_search == 1 && strcmp(back.search_pattern, "pat") == 0 &&
          back.search_block == 1 && back.search_case == 0);
    CHECK(back.has_scrap == 1 && strcmp(back.scrap_text, "scrap text\n") == 0);
    CHECK_TEXT(back.scrap_type, "line");
    state_free(&back);

    /* The lines of the one which writes come last, and the limit cuts the
     * oldest. */
    for (i = 0; i < 6; i++) {
        char text[16];

        snprintf(text, sizeof text, "n%d", i);
        CHECK(state_history_add(&one, "search", text) == 0);
    }
    CHECK(statedir_global_save(&sd, &one, 3, message, sizeof message) ==
          STATEDIR_OK);
    state_init(&back);
    CHECK(statedir_global_load(&sd, &back, message, sizeof message) ==
          STATEDIR_OK);
    list = state_history_get(&back, "search");
    CHECK(list != NULL && list->count == 5);
    CHECK(list != NULL && strcmp(list->items[0], "n1") == 0 &&
          strcmp(list->items[4], "n5") == 0);
    CHECK(back.history_limit == 5);
    state_free(&back);

    /* The search settings of the file stay when the writer has none. */
    CHECK(statedir_global_save(&sd, &two, 4, message, sizeof message) ==
          STATEDIR_OK);
    state_init(&back);
    CHECK(statedir_global_load(&sd, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(back.has_search == 1 && strcmp(back.search_pattern, "pat") == 0);
    state_free(&back);

    /* The files have mode 0600. */
    helper_path(sd.root, "history.txt", path, sizeof path);
    CHECK(mode_of(path) == 0600);
    helper_path(sd.root, "scrap.txt", path, sizeof path);
    CHECK(mode_of(path) == 0600);
    helper_path(sd.root, "history.lock", path, sizeof path);
    CHECK(mode_of(path) == 0600);

    /* A held lock stops a writer (the test does not wait for it). */
    sd.lock_try = 1;
    lock = open(path, O_RDWR);
    CHECK(lock >= 0 && flock(lock, LOCK_EX) == 0);
    CHECK(statedir_global_save(&sd, &one, 5, message, sizeof message) ==
          STATEDIR_ERROR);
    CHECK(strstr(message, "locked") != NULL);
    CHECK(flock(lock, LOCK_UN) == 0);
    close(lock);
    CHECK(statedir_global_save(&sd, &one, 5, message, sizeof message) ==
          STATEDIR_OK);

    /* A secret history is not written and not read. */
    CHECK(state_history_add(&one, "password", "hunter2") == 2);
    {
        char *text;
        size_t length = 0;
        const char *secret = "[history]\nsearch=\"a\"\n"
            "token=\"hunter2\"\n";

        helper_path(sd.root, "history.txt", path, sizeof path);
        text = helper_get(path, &length);
        CHECK(text != NULL && strstr(text, "hunter2") == NULL);
        free(text);

        CHECK(helper_put(path, secret, strlen(secret)) == 0);
    }
    state_init(&back);
    CHECK(statedir_global_load(&sd, &back, message, sizeof message) ==
          STATEDIR_OK);
    CHECK(state_history_get(&back, "token") == NULL);
    CHECK(state_history_get(&back, "search") != NULL);
    state_free(&back);

    /* A write which fails leaves the old file whole. */
    helper_path(sd.root, "history.txt", path, sizeof path);
    {
        char *old;
        size_t old_length = 0;
        enum helper_call kind;

        old = helper_get(path, &old_length);
        CHECK(old != NULL);
        for (kind = HELPER_WRITE; kind < HELPER_CALLS && old != NULL;
             kind++) {
            helper_ops_start();
            helper_fail_at[kind] = 1;
            CHECK(statedir_global_save(&sd, &two, 6, message,
                                       sizeof message) == STATEDIR_ERROR);
            helper_ops_stop();
            CHECK(helper_file_is(path, old, old_length));
        }
        free(old);
    }

    /* A newer version of the file is moved aside, kept whole, and replaced
     * by a good one; so is a file which is not a state file. */
    {
        const char *newer = "[session]\nversion=9\n[history]\nsearch=\"z\"\n";
        char aside[PATH_MAX + 32];

        CHECK(helper_put(path, newer, strlen(newer)) == 0);
        reported[0] = '\0';
        CHECK(statedir_global_save(&sd, &two, 7, message, sizeof message) ==
              STATEDIR_OK);
        CHECK(strstr(reported, "newer version") != NULL);
        snprintf(aside, sizeof aside, "%s.newer", path);
        CHECK(helper_file_is(aside, newer, strlen(newer)));
        CHECK(helper_file_is(path, newer, strlen(newer)) == 0);
        CHECK(helper_put(path, "junk\n", 5) == 0);
        reported[0] = '\0';
        CHECK(statedir_global_save(&sd, &two, 8, message, sizeof message) ==
              STATEDIR_OK);
        CHECK(strstr(reported, "is not a state file") != NULL);
        snprintf(aside, sizeof aside, "%s.bad", path);
        CHECK(helper_file_is(aside, "junk\n", 5));
    }
    state_free(&one);
    state_free(&two);
}


/* Make a record file directly (fast), with its path and the time of use. */
static void
raw_record(const struct statedir *sd, const char *path, long long used)
{
    char name[PATH_MAX * 2];
    char text[PATH_MAX + 200];

    record_name(sd, path, 1, name, sizeof name);
    mkdir(name, 0700);
    record_name(sd, path, 2, name, sizeof name);
    snprintf(text, sizeof text, "[record]\nversion=1\npath=\"%s\"\n"
             "cursor=2,2\ntop=1,1\nused=%lld\n", path, used);
    CHECK(helper_put(name, text, strlen(text)) == 0);
}


static int
has_record(struct statedir *sd, const char *path)
{
    struct statedir_record record;
    char message[PATH_MAX];

    return statedir_record_get(sd, path, &record, message,
                               sizeof message) == STATEDIR_OK;
}


static void
test_prune(void)
{
    struct statedir sd;
    char path[64];
    char message[PATH_MAX * 2];
    size_t examined;
    size_t removed;
    int i;
    int left = 0;
    long long day = 86400;
    long long now = 1000 * day;

    fresh(&sd, "prune");
    CHECK(statedir_make(&sd, message, sizeof message) == 0);

    /* An empty directory: nothing happens, and nothing fails. */
    CHECK(statedir_prune(&sd, now, 365, 200, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined == 0 && removed == 0);

    for (i = 0; i < 50; i++) {
        snprintf(path, sizeof path, "/gone/old%d", i);
        raw_record(&sd, path, now - 400 * day);
        snprintf(path, sizeof path, "/gone/new%d", i);
        raw_record(&sd, path, now - 10 * day);
    }
    snprintf(path, sizeof path, "/gone/edge");
    raw_record(&sd, path, now - 365 * day);

    /* Zero days: never. */
    CHECK(statedir_prune(&sd, now, 0, 200, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined == 0 && removed == 0 && has_record(&sd, "/gone/old3"));

    /* Old records go, young ones stay, the edge (exactly the age) stays; the
     * files do not exist and the records go by age only.  The work of one
     * call is bounded; the cursor goes on. */
    CHECK(statedir_prune(&sd, now, 365, 10, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined <= 10);
    CHECK(removed <= examined);
    for (i = 0; i < 80; i++) {
        size_t seen;
        size_t gone;

        CHECK(statedir_prune(&sd, now, 365, 10, &seen, &gone, message,
                             sizeof message) == STATEDIR_OK);
        CHECK(seen <= 10);
        LMSB_UNUSED(gone);
    }
    for (i = 0; i < 50; i++) {
        snprintf(path, sizeof path, "/gone/old%d", i);
        CHECK(has_record(&sd, path) == 0);
        snprintf(path, sizeof path, "/gone/new%d", i);
        left += has_record(&sd, path);
    }
    CHECK(left == 50);
    CHECK(has_record(&sd, "/gone/edge"));
    removed = 0;
    for (i = 0; i < 20; i++) {
        size_t gone = 0;

        CHECK(statedir_prune(&sd, now + day, 365, 1000, &examined, &gone,
                             message, sizeof message) == STATEDIR_OK);
        removed += gone;
    }
    CHECK(removed == 1);
    CHECK(has_record(&sd, "/gone/edge") == 0);

    /* The cursor file is private. */
    snprintf(path, sizeof path, "prune/prune.txt");
    helper_path(root, path, message, sizeof message);
    CHECK(mode_of(message) == 0600);
}


/* Two names whose records are in the same directory (the one of 42). */
static void
same_bucket(char *first, char *second, size_t size)
{
    int i;
    int found = 0;

    for (i = 0; i < 100000 && found < 2; i++) {
        char name[64];

        snprintf(name, sizeof name, "/gone/q%d", i);
        if ((statedir_hash(name) >> 56) == 42) {
            snprintf(found == 0 ? first : second, size, "%s", name);
            found++;
        }
    }
    CHECK(found == 2);
}


static void
cursor_is(const struct statedir *sd, const char *want)
{
    char path[PATH_MAX];
    char *text;
    size_t length = 0;

    helper_path(sd->root, "prune.txt", path, sizeof path);
    text = helper_get(path, &length);
    CHECK(text != NULL);
    if (text != NULL) {
        CHECK_TEXT(text, want);
        free(text);
    }
}


static void
test_prune_cursor(void)
{
    struct statedir sd;
    char message[PATH_MAX * 2];
    char first[64];
    char second[64];
    char want[128];
    size_t examined;
    size_t removed;
    unsigned long long low;
    unsigned long long high;
    int i;

    fresh(&sd, "cursor");
    CHECK(statedir_make(&sd, message, sizeof message) == 0);

    /* An empty directory: sixteen directories are looked at in a call. */
    CHECK(statedir_prune(&sd, 100, 1, 200, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    cursor_is(&sd, "bucket=16\nafter=\n");
    CHECK(statedir_prune(&sd, 100, 1, 200, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    cursor_is(&sd, "bucket=32\nafter=\n");

    /* One record at a time: the cursor stops after the record looked at and
     * the next call goes on with the next one. */
    same_bucket(first, second, sizeof first);
    raw_record(&sd, first, 99);
    raw_record(&sd, second, 99);
    low = statedir_hash(first);
    high = statedir_hash(second);
    if (low > high) {
        unsigned long long swap = low;

        low = high;
        high = swap;
    }
    CHECK(statedir_prune(&sd, 100, 1, 1, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined == 1 && removed == 0);
    snprintf(want, sizeof want, "bucket=42\nafter=%016llx\n", low);
    cursor_is(&sd, want);
    CHECK(statedir_prune(&sd, 100, 1, 1, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined == 1 && removed == 0);
    CHECK(high > low);
    cursor_is(&sd, "bucket=43\nafter=\n");

    /* The directory is finished: the next one follows, and after the last
     * directory the first (16 directories at most in a call). */
    CHECK(statedir_prune(&sd, 100, 1, 1, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    CHECK(examined == 0);
    cursor_is(&sd, "bucket=59\nafter=\n");
    for (i = 0; i < 12; i++) {
        CHECK(statedir_prune(&sd, 100, 1, 1, &examined, &removed, message,
                             sizeof message) == STATEDIR_OK);
    }
    cursor_is(&sd, "bucket=251\nafter=\n");
    CHECK(statedir_prune(&sd, 100, 1, 1, &examined, &removed, message,
                         sizeof message) == STATEDIR_OK);
    cursor_is(&sd, "bucket=11\nafter=\n");
}


static void
test_many(void)
{
    struct statedir sd;
    struct statedir_record record;
    char path[64];
    char message[PATH_MAX * 2];
    size_t examined;
    size_t removed;
    unsigned long before;
    size_t total;
    int i;

    /* A hundred thousand records, made without the cost of the safe write:
     * a start reads the same number of files as with a hundred. */
    fresh(&sd, "many");
    CHECK(statedir_make(&sd, message, sizeof message) == 0);
    for (i = 0; i < 100000; i++) {
        snprintf(path, sizeof path, "/gone/file%d", i);
        raw_record(&sd, path, i % 2 == 0 ? 1000 : 900000);
    }
    CHECK(has_record(&sd, "/gone/file77"));
    CHECK(has_record(&sd, "/gone/file99999"));
    CHECK(has_record(&sd, "/gone/none") == 0);

    /* One lookup reads one file. */
    before = sd.reads;
    CHECK(statedir_record_get(&sd, "/gone/file500", &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(sd.reads - before == 1);

    /* One pruning looks at no more than 200 records, whatever the number. */
    before = sd.reads;
    CHECK(statedir_prune(&sd, 1000000, 10, STATEDIR_PRUNE_LOOK, &examined,
                         &removed, message, sizeof message) == STATEDIR_OK);
    CHECK(examined == STATEDIR_PRUNE_LOOK);
    CHECK(sd.reads - before <= STATEDIR_PRUNE_LOOK + 1);
    CHECK(removed > 0 && removed <= STATEDIR_PRUNE_LOOK);

    /* The same call on a small directory reads at most as many. */
    fresh(&sd, "few");
    CHECK(statedir_make(&sd, message, sizeof message) == 0);
    for (i = 0; i < 100; i++) {
        snprintf(path, sizeof path, "/gone/file%d", i);
        raw_record(&sd, path, 1000);
    }
    before = sd.reads;
    total = 0;
    for (i = 0; i < 20; i++) {
        CHECK(statedir_prune(&sd, 1000000, 10, STATEDIR_PRUNE_LOOK,
                             &examined, &removed, message,
                             sizeof message) == STATEDIR_OK);
        total += examined;
    }
    CHECK(total == 100);
    CHECK(sd.reads - before <= 100 + 40);
}


/* ---- The model test ---- */

#define MODEL_FILES 6
#define MODEL_PROJECTS 3

struct model_file {
    int has;
    unsigned long line;
    unsigned long column;
    unsigned long top;
    long long used;
};

static unsigned long seed;


static unsigned long
random_below(unsigned long limit)
{
    seed = (seed * 1103515245UL + 12345UL) & 0x7fffffffUL;

    return (seed >> 8) % limit;
}


static void
test_model_seed(unsigned long number)
{
    struct statedir process[2];
    struct model_file model[MODEL_FILES];
    char files[MODEL_FILES][PATH_MAX];
    int project_has[MODEL_PROJECTS];
    size_t project_files[MODEL_PROJECTS];
    char project_name[MODEL_PROJECTS][32];
    char message[PATH_MAX * 2];
    char label[32];
    int step;
    int i;

    seed = number;
    snprintf(label, sizeof label, "model%lu", number);
    fresh(&process[0], label);
    fresh(&process[1], label);
    memset(model, 0, sizeof model);
    memset(project_has, 0, sizeof project_has);
    memset(project_files, 0, sizeof project_files);
    for (i = 0; i < MODEL_FILES; i++) {
        char name[64];

        snprintf(name, sizeof name, "%s_f%d.txt", label, i);
        make_file(name, "text", files[i], sizeof files[i]);
    }
    for (i = 0; i < MODEL_PROJECTS; i++) {
        snprintf(project_name[i], sizeof project_name[i], "/proj/%lu/%d",
                 number, i);
    }
    for (step = 0; step < 400; step++) {
        struct statedir *sd = &process[random_below(2)];
        size_t k = random_below(MODEL_FILES);
        size_t p = random_below(MODEL_PROJECTS);
        unsigned long action = random_below(4);

        if (action == 0) {
            struct statedir_record record;

            statedir_record_init(&record, files[k]);
            record.line = random_below(1000) + 1;
            record.column = random_below(80) + 1;
            record.top_line = random_below(1000) + 1;
            record.used = step;
            CHECK(statedir_record_put(sd, &record, message,
                                      sizeof message) == STATEDIR_OK);
            model[k].has = 1;
            model[k].line = record.line;
            model[k].column = record.column;
            model[k].top = record.top_line;
            model[k].used = step;
        } else if (action == 1) {
            struct statedir_record record;
            enum statedir_status status =
                statedir_record_get(sd, files[k], &record, message,
                                    sizeof message);

            CHECK(status == (model[k].has != 0 ? STATEDIR_OK :
                             STATEDIR_MISSING));
            if (status == STATEDIR_OK && model[k].has != 0) {
                CHECK(record.line == model[k].line);
                CHECK(record.column == model[k].column);
                CHECK(record.top_line == model[k].top);
                CHECK(record.used == model[k].used);
            }
        } else if (action == 2) {
            struct session_state state;
            size_t count = random_below(4);
            size_t j;

            state_init(&state);
            CHECK(state_set_project(&state, project_name[p]) == 0);
            for (j = count; j > 0; j--) {
                CHECK(state_file_note(&state, files[(k + j) % MODEL_FILES],
                                      1, 1, 1, 1) == 0);
            }
            CHECK(statedir_session_save(sd, &state, step, message,
                                        sizeof message) == STATEDIR_OK);
            project_has[p] = 1;
            project_files[p] = state.file_count;
            state_free(&state);
        } else {
            struct session_state state;
            enum statedir_status status;

            state_init(&state);
            CHECK(state_set_project(&state, project_name[p]) == 0);
            status = statedir_session_load(sd, project_name[p], &state,
                                           message, sizeof message);
            CHECK(status == (project_has[p] != 0 ? STATEDIR_OK :
                             STATEDIR_MISSING));
            if (project_has[p] != 0) {
                CHECK(state.file_count == project_files[p]);
            }
            state_free(&state);
        }
    }
}


static void
test_model(void)
{
    test_model_seed(1);
    test_model_seed(2);
    test_model_seed(3);
    test_model_seed(4);
    test_model_seed(5);
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bsdir") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    umask(022);
    test_locate();
    test_hash();
    test_canonical_link();
    test_record_text();
    test_record_files();
    test_collisions();
    test_record_failures();
    test_sessions();
    test_session_variants();
    test_global();
    test_prune();
    test_prune_cursor();
    test_many();
    test_model();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_statedir: %d checks failed\n", failures);

        return 1;
    }
    printf("test_statedir: all checks passed\n");

    return 0;
}
