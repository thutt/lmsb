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
 * Unit test of the session package: the policies of the backup and the
 * refusal to write a file which is read only on the disk.  Nothing here reads
 * the clock or waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "lang.h"
#include "files.h"
#include "session_helpers.h"
#include "idle.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root_dir[PATH_MAX];


/* ---- Files: the backup policies and the read-only check ---- */

static void
save_text(struct file *file, struct buffer *buffer, const char *text)
{
    char message[PATH_MAX + 200];

    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);
    CHECK(file_save(file, 0, message, sizeof message) == FILES_OK);
}


static void
test_backup_policies(void)
{
    char dir[PATH_MAX];
    char path[PATH_MAX];
    char name[PATH_MAX + 16];
    char message[PATH_MAX + 200];
    struct buffer *buffer = buffer_new();
    struct file file;
    int n;

    helper_path(root_dir, "backups", dir, sizeof dir);
    CHECK(mkdir(dir, 0700) == 0);
    helper_path(dir, "f.txt", path, sizeof path);
    CHECK(helper_put(path, "v0\n", 3) == 0);
    file_init(&file, buffer);
    CHECK(file_open(&file, path, message, sizeof message) == FILES_OK);

    /* The default policy is once. */
    CHECK(file.backup == FILE_BACKUP_ONCE);
    CHECK(file_set_backup(&file, 7) == FILE_BACKUP_ONCE);
    CHECK(file.backup == FILE_BACKUP_ONCE);
    CHECK(file_set_backup(&file, -1) == FILE_BACKUP_ONCE);
    CHECK(file.backup == FILE_BACKUP_ONCE);
    snprintf(name, sizeof name, "%s.bak", path);
    save_text(&file, buffer, "v1\n");
    CHECK(helper_file_is(name, "v0\n", 3) != 0);
    save_text(&file, buffer, "v2\n");
    CHECK(helper_file_is(name, "v0\n", 3) != 0);

    /* Every: each save replaces the backup with the text before it. */
    CHECK(file_set_backup(&file, FILE_BACKUP_EVERY) == FILE_BACKUP_ONCE);
    save_text(&file, buffer, "v3\n");
    CHECK(helper_file_is(name, "v2\n", 3) != 0);
    save_text(&file, buffer, "v4\n");
    CHECK(helper_file_is(name, "v3\n", 3) != 0);

    /* None: the backup stays as it is. */
    CHECK(file_set_backup(&file, FILE_BACKUP_NONE) == FILE_BACKUP_EVERY);
    save_text(&file, buffer, "v5\n");
    CHECK(helper_file_is(name, "v3\n", 3) != 0);

    /* Numbered: a new copy for each save, the oldest go beyond the limit. */
    CHECK(file_backup_keep() == FILE_BACKUP_KEEP);
    file_set_backup_keep(3);
    CHECK(file_backup_keep() == 3);
    CHECK(file_set_backup(&file, FILE_BACKUP_NUMBERED) == FILE_BACKUP_NONE);
    for (n = 6; n <= 11; n++) {
        char text[16];

        snprintf(text, sizeof text, "v%d\n", n);
        save_text(&file, buffer, text);
    }
    snprintf(name, sizeof name, "%s.~1~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~2~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~3~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~4~", path);
    CHECK(helper_file_is(name, "v8\n", 3) != 0);
    snprintf(name, sizeof name, "%s.~5~", path);
    CHECK(helper_file_is(name, "v9\n", 3) != 0);
    snprintf(name, sizeof name, "%s.~6~", path);
    CHECK(helper_file_is(name, "v10\n", 4) != 0);
    snprintf(name, sizeof name, "%s.~7~", path);
    CHECK(helper_exists(name) == 0);
    file_set_backup_keep(0);
    CHECK(file_backup_keep() == 1);
    file_set_backup_keep(100000);
    CHECK(file_backup_keep() == FILE_BACKUP_SCAN);
    file_set_backup_keep(FILE_BACKUP_KEEP);

    /* Numbered copies in the directory of the backups. */
    {
        char backup_dir[PATH_MAX];

        helper_path(dir, "bk", backup_dir, sizeof backup_dir);
        file_set_backup_dir(backup_dir);
        save_text(&file, buffer, "v12\n");
        CHECK(helper_count_entries(backup_dir) == 1);
        save_text(&file, buffer, "v13\n");
        CHECK(helper_count_entries(backup_dir) == 2);
        file_set_backup_dir("");
    }

    /* A new file has nothing to keep: no backup, and no failure. */
    helper_path(dir, "new.txt", path, sizeof path);
    CHECK(file_set_path(&file, path, message, sizeof message) == FILES_OK);
    save_text(&file, buffer, "n1\n");
    snprintf(name, sizeof name, "%s.~1~", path);
    CHECK(helper_exists(name) == 0);
    save_text(&file, buffer, "n2\n");
    CHECK(helper_file_is(name, "n1\n", 3) != 0);
    file_release(&file);
    buffer_free(buffer);
}


static void
test_read_only_disk(void)
{
    char path[PATH_MAX];
    char message[PATH_MAX + 200];
    struct buffer *buffer = buffer_new();
    struct file file;

    helper_path(root_dir, "ro.txt", path, sizeof path);
    CHECK(helper_put(path, "locked\n", 7) == 0);
    file_init(&file, buffer);
    CHECK(file_open(&file, path, message, sizeof message) == FILES_OK);
    CHECK(buffer_load_bytes(buffer, "changed\n", 8) == 0);
    CHECK(chmod(path, 0444) == 0);
    if (access(path, W_OK) != 0) {
        CHECK(file_save(&file, 0, message, sizeof message) ==
              FILES_READ_ONLY);
        CHECK(strstr(message, "read only on the disk") != NULL);
        CHECK(file_save(&file, 1, message, sizeof message) ==
              FILES_READ_ONLY);
        CHECK(helper_file_is(path, "locked\n", 7) != 0);

        /* Writing anyway keeps the mode of the file. */
        CHECK(file_save_as_allowed(&file, 0, 1, message, sizeof message) ==
              FILES_OK);
        CHECK(helper_file_is(path, "changed\n", 8) != 0);
        {
            struct stat info;

            CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0444);
        }
        CHECK(buffer_load_bytes(buffer, "again\n", 6) == 0);
        CHECK(chmod(path, 0644) == 0);
        CHECK(file_save(&file, 0, message, sizeof message) == FILES_OK);
        CHECK(helper_file_is(path, "again\n", 6) != 0);
    }
    file_release(&file);
    buffer_free(buffer);
}


int
main(void)
{
    CHECK(helper_make_root(root_dir, sizeof root_dir, "session") == 0);
    test_backup_policies();
    test_read_only_disk();
    helper_remove_tree(root_dir);
    if (failures != 0) {
        printf("test_session: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_session: all checks passed\n");

    return 0;
}
