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
 * Autosave.  See autosave.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "autosave.h"

#include "buffer.h"
#include "config.h"
#include "conv.h"
#include "unused.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NAME_LIMIT 200
#define SUFFIX ".asv"


long long
autosave_system_clock(void *context)
{
    struct timespec now;

    LMSB_UNUSED(context);
    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


void
autosave_init(struct autosave *autosave, autosave_clock clock, void *context)
{
    memset(autosave, 0, sizeof *autosave);
    autosave->clock = clock != NULL ? clock : autosave_system_clock;
    autosave->clock_context = context;
    autosave->enabled = 1;
    autosave->idle_ms = AUTOSAVE_IDLE_MS;
    autosave->interval_ms = AUTOSAVE_INTERVAL_MS;
    autosave->last_activity = autosave->clock(context);
}


static long long
now_of(const struct autosave *autosave)
{
    return autosave->clock(autosave->clock_context);
}


int
autosave_default_directory(const char *xdg, const char *home, char *path,
                           size_t size)
{
    int length;

    if (xdg != NULL && xdg[0] != '\0') {
        length = snprintf(path, size, "%s/lmsb/recovery", xdg);
    } else if (home != NULL && home[0] != '\0') {
        length = snprintf(path, size, "%s/.local/state/lmsb/recovery", home);
    } else {
        return 1;
    }

    return length < 0 || conv_size(length) >= size;
}


void
autosave_configure(struct autosave *autosave, const struct config *config,
                   const char *fallback_directory)
{
    const char *directory = config_string(config, "autosave::dir",
                                          fallback_directory);

    autosave->enabled = config_bool(config, "autosave", 1);
    autosave->idle_ms = config_int(config, "autosave::idle",
                                   AUTOSAVE_IDLE_MS / 1000) * 1000;
    autosave->interval_ms = config_int(config, "autosave::interval",
                                       AUTOSAVE_INTERVAL_MS / 1000) * 1000;
    autosave->directory[0] = '\0';
    if (directory != NULL && strlen(directory) < sizeof autosave->directory) {
        snprintf(autosave->directory, sizeof autosave->directory, "%s",
                 directory);
    }
}


void
autosave_activity(struct autosave *autosave)
{
    autosave->last_activity = now_of(autosave);
}


/* ---- Names ---- */

static unsigned long
hash_text(const char *text)
{
    unsigned long hash = 2166136261UL;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        hash ^= conv_uchar(text[i]);
        hash = (hash * 16777619UL) & 0xffffffffUL;
    }

    return hash;
}


/* The path made whole: a relative path gets the working directory. */
static void
whole_path(const char *path, char *whole, size_t size)
{
    char directory[PATH_MAX];

    if (path[0] == '/' || getcwd(directory, sizeof directory) == NULL) {
        snprintf(whole, size, "%s", path);
    } else {
        snprintf(whole, size, "%s/%s", directory, path);
    }
}


int
autosave_recovery_path(const struct autosave *autosave, const char *path,
                       char *out, size_t size)
{
    static const char digits[] = "0123456789ABCDEF";
    char whole[PATH_MAX * 2];
    char name[PATH_MAX * 3 + 16];
    size_t used = 0;
    size_t i;
    int length;

    if (autosave->directory[0] == '\0' || path[0] == '\0') {
        return 1;
    }
    whole_path(path, whole, sizeof whole);
    for (i = 0; whole[i] != '\0'; i++) {
        char c = whole[i];
        unsigned char byte = conv_byte(c);

        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') {
            name[used] = c;
            used++;
        } else {
            name[used] = '%';
            name[used + 1] = digits[byte >> 4];
            name[used + 2] = digits[byte & 15];
            used += 3;
        }
    }
    name[used] = '\0';
    if (used > NAME_LIMIT) {
        char tail[NAME_LIMIT];

        snprintf(tail, sizeof tail, "%s", name + used - (NAME_LIMIT - 12));
        snprintf(name, sizeof name, "%s-%08lx", tail, hash_text(whole));
    }
    length = snprintf(out, size, "%s/%s%s", autosave->directory, name,
                      SUFFIX);

    return length < 0 || conv_size(length) >= size;
}


/* ---- Entries ---- */

static struct autosave_entry *
find_entry(struct autosave *autosave, const struct file *file, int make)
{
    size_t i;
    struct autosave_entry *entry;

    for (i = 0; i < autosave->entry_count; i++) {
        if (autosave->entries[i].file == file) {
            return &autosave->entries[i];
        }
    }
    if (make == 0 || autosave->entry_count == AUTOSAVE_FILES) {
        return NULL;
    }
    entry = &autosave->entries[autosave->entry_count];
    autosave->entry_count++;
    memset(entry, 0, sizeof *entry);
    entry->file = file;
    entry->saved_changes = buffer_change_count(file->buffer);
    entry->up_to_date = 0;
    entry->dirty_since = -1;
    entry->retry_at = -1;

    return entry;
}


static void
remove_recovery(struct autosave_entry *entry)
{
    if (entry->has_recovery != 0) {
        unlink(entry->recovery);
        entry->has_recovery = 0;
    }
}


/* Write the recovery file of an entry.  Returns zero on success. */
static int
write_entry(struct autosave *autosave, struct autosave_entry *entry,
            char *message, size_t size)
{
    char path[PATH_MAX * 2];
    char *bytes;
    size_t length = 0;
    int result;

    if (entry->file->path == NULL) {
        snprintf(path, sizeof path, "%s/unnamed-%zu%s", autosave->directory,
                 conv_size(entry - autosave->entries), SUFFIX);
    } else if (autosave_recovery_path(autosave, entry->file->path, path,
                                      sizeof path) != 0) {
        snprintf(message, size, "Autosave failed: no recovery directory.");

        return 1;
    }
    if (strlen(path) >= sizeof entry->recovery) {
        snprintf(message, size, "Autosave failed: the path is too long.");

        return 1;
    }
    bytes = buffer_to_bytes(entry->file->buffer, &length);
    if (bytes == NULL) {
        snprintf(message, size, "Autosave failed: out of memory.");

        return 1;
    }
    result = config_write_atomic(path, bytes, length, message, size);
    free(bytes);
    if (result != 0) {
        char text[PATH_MAX * 2 + 64];

        snprintf(text, sizeof text, "Autosave failed: %s", message);
        snprintf(message, size, "%s", text);

        return 1;
    }
    memcpy(entry->recovery, path, strlen(path) + 1);
    entry->has_recovery = 1;

    return 0;
}


static int
run(struct autosave *autosave, struct file *const *files, size_t count,
    int force, char *message, size_t size)
{
    long long now = now_of(autosave);
    int written = 0;
    int failed = 0;
    size_t i;

    message[0] = '\0';
    for (i = 0; i < count; i++) {
        struct autosave_entry *entry = find_entry(autosave, files[i], 1);
        unsigned long changes;
        int idle_due;
        int interval_due;
        int retry_ok;

        if (entry == NULL) {
            continue;
        }
        changes = buffer_change_count(files[i]->buffer);
        if (file_is_modified(files[i]) == 0) {
            remove_recovery(entry);
            entry->saved_changes = changes;
            entry->up_to_date = 1;
            entry->dirty_since = -1;
            entry->retry_at = -1;
            continue;
        }
        if (force == 0 &&
            (autosave->enabled == 0 || autosave->directory[0] == '\0')) {
            continue;
        }
        if (force == 0 && entry->up_to_date != 0 &&
            changes == entry->saved_changes) {
            continue;
        }
        if (entry->dirty_since < 0) {
            entry->dirty_since = now;
        }
        idle_due = now - autosave->last_activity >= autosave->idle_ms;
        interval_due = now - entry->dirty_since >= autosave->interval_ms;
        retry_ok = entry->retry_at < 0 || now >= entry->retry_at;
        if (force == 0 && (retry_ok == 0 ||
                           (idle_due == 0 && interval_due == 0))) {
            continue;
        }
        if (write_entry(autosave, entry, message, size) != 0) {
            entry->retry_at = now + AUTOSAVE_RETRY_MS;
            failed = 1;
            continue;
        }
        entry->saved_changes = changes;
        entry->up_to_date = 1;
        entry->dirty_since = -1;
        entry->retry_at = -1;
        written++;
    }
    if (failed != 0) {
        return -1;
    }
    if (written > 0) {
        snprintf(message, size, "Autosave complete.");
    }

    return written;
}


int
autosave_poll(struct autosave *autosave, struct file *const *files,
              size_t count, char *message, size_t size)
{
    return run(autosave, files, count, 0, message, size);
}


int
autosave_now(struct autosave *autosave, struct file *const *files,
             size_t count, char *message, size_t size)
{
    return run(autosave, files, count, 1, message, size);
}


long long
autosave_next_ms(struct autosave *autosave, struct file *const *files,
                 size_t count)
{
    long long now = now_of(autosave);
    long long best = -1;
    size_t i;

    if (autosave->enabled == 0 || autosave->directory[0] == '\0') {
        return -1;
    }
    for (i = 0; i < count; i++) {
        struct autosave_entry *entry = find_entry(autosave, files[i], 1);
        long long since;
        long long by_idle;
        long long by_interval;
        long long due;

        if (entry == NULL || file_is_modified(files[i]) == 0 ||
            (entry->up_to_date != 0 &&
             buffer_change_count(files[i]->buffer) == entry->saved_changes)) {
            continue;
        }
        since = entry->dirty_since >= 0 ? entry->dirty_since : now;
        by_idle = autosave->last_activity + autosave->idle_ms - now;
        by_interval = since + autosave->interval_ms - now;
        due = by_idle < by_interval ? by_idle : by_interval;
        if (entry->retry_at >= 0 && entry->retry_at - now > due) {
            due = entry->retry_at - now;
        }
        if (due < 0) {
            due = 0;
        }
        if (best < 0 || due < best) {
            best = due;
        }
    }

    return best;
}


void
autosave_discard(struct autosave *autosave, const struct file *file)
{
    struct autosave_entry *entry = find_entry(autosave, file, 0);

    if (entry != NULL) {
        remove_recovery(entry);
        entry->saved_changes = buffer_change_count(file->buffer);
        entry->up_to_date = 1;
        entry->dirty_since = -1;
    }
}


void
autosave_discard_all(struct autosave *autosave)
{
    size_t i;

    for (i = 0; i < autosave->entry_count; i++) {
        remove_recovery(&autosave->entries[i]);
    }
}


int
autosave_pending(const struct autosave *autosave, const char *path, char *out,
                 size_t size)
{
    struct stat recovery;
    struct stat original;

    if (autosave_recovery_path(autosave, path, out, size) != 0) {
        return 0;
    }
    if (stat(out, &recovery) != 0 || S_ISREG(recovery.st_mode) == 0) {
        return 0;
    }
    if (stat(path, &original) == 0) {
        if (recovery.st_mtim.tv_sec < original.st_mtim.tv_sec ||
            (recovery.st_mtim.tv_sec == original.st_mtim.tv_sec &&
             recovery.st_mtim.tv_nsec < original.st_mtim.tv_nsec)) {
            return 0;
        }
    }

    return 1;
}


int
autosave_recover(struct autosave *autosave, struct file *file, char *message,
                 size_t size)
{
    char path[PATH_MAX * 2];
    char *bytes = NULL;
    size_t length = 0;
    struct autosave_entry *entry;
    int result;

    message[0] = '\0';
    if (file->path == NULL ||
        autosave_recovery_path(autosave, file->path, path, sizeof path) != 0) {
        snprintf(message, size, "There is no recovery file for this file.");

        return 1;
    }
    result = config_read_file(path, &bytes, &length);
    if (result != 0) {
        snprintf(message, size, "%s: the recovery file cannot be read.",
                 path);

        return 1;
    }
    if (buffer_load_bytes(file->buffer, bytes, length) != 0) {
        free(bytes);
        snprintf(message, size, "%s: out of memory.", path);

        return 1;
    }
    free(bytes);
    /* A change which leaves the text as it is makes the buffer modified. */
    buffer_insert(file->buffer, 0, 0, " ", 1);
    buffer_delete(file->buffer, 0, 0, 0, 1);
    entry = find_entry(autosave, file, 1);
    if (entry != NULL && strlen(path) < sizeof entry->recovery) {
        memcpy(entry->recovery, path, strlen(path) + 1);
        entry->has_recovery = 1;
        entry->saved_changes = buffer_change_count(file->buffer);
        entry->up_to_date = 1;
        entry->dirty_since = -1;
    }

    return 0;
}


int
autosave_drop_pending(const struct autosave *autosave, const char *path)
{
    char out[PATH_MAX * 2];

    if (autosave_recovery_path(autosave, path, out, sizeof out) != 0) {
        return 1;
    }

    return unlink(out) != 0;
}
