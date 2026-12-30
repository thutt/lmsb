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
 * Files: reading a file into a buffer and saving a buffer to a file.  Nothing
 * here knows of X, of the screen or of the macro engine.
 *
 * A "file" ties a buffer to a path.  It remembers the path, the identity of
 * what is on the disk (the device, the inode and the modification time of
 * the file as it was last read or written), whether backups are on, and
 * whether the first save of the session has been made.  lmsb has one buffer
 * now; the interface is in terms of this structure so that a list of files
 * can follow.
 *
 * Messages.  Every function which can fail returns a status and writes a
 * message into the buffer it is given: the path, a colon and the text of
 * strerror, or a sentence.  Nothing here aborts or prints.
 *
 * Saving.  file_save never changes the target before the new bytes are safe:
 *
 *   1. The bytes go to a temporary file in the directory of the target, made
 *      with mkstemp (a name which cannot collide; mode 0600 at first).
 *   2. The permission bits of an existing target are copied to it and, where
 *      the system allows, its owner and group.  For a new file the mode is
 *      0666 with the umask taken away.
 *   3. The temporary file is flushed to disk (fsync) and closed.
 *   4. The backup is made (see below).
 *   5. The temporary file replaces the target with rename, which is atomic.
 *
 * On any failure the target is as it was and the temporary file is removed.
 * A path which is a symbolic link is followed: the file the link points to
 * is replaced and the link stays.  The target must be a regular file or not
 * exist; a directory, a device or a pipe is an error.  A target with more
 * than one hard link is replaced by a new file, so the other names keep the
 * old bytes.
 *
 * Backup.  The rule is: before the FIRST save of a file in a session, if the
 * target exists and backups are on, the old file is kept as NAME.bak in the
 * same directory, where NAME is the whole name of the target with its
 * extension (so "a.c" gives "a.c.bak" and "a" gives "a.bak", and two files
 * never share a backup).  The backup is made by a hard link to the old file
 * (a copy where the system refuses a link), before the rename, so the target
 * never disappears; an older backup of the same name is replaced.  It is made
 * once for each session and file: a later save makes none, and a first save
 * made while backups are off, or of a file which did not exist, makes none
 * and also uses up the first save.  A symbolic link is followed first, so the
 * backup stands next to the file which is replaced.  A failure to make the
 * backup is an error and nothing is written; switch backups off to save
 * without one.  Changing the output name starts the count again.
 *
 * Disk identity.  A file remembers the device, the inode, the size and the
 * modification time of what it read or wrote, or that nothing existed.  The
 * size is there because the clock of a file system is coarse: two writes
 * close together can have the same modification time.  file_save compares
 * them with the disk first; when they differ (another program changed,
 * replaced, made or removed the file) it writes nothing and returns
 * FILES_CHANGED, and the caller decides whether to call file_save again with
 * "force" set.  The decision to overwrite is the caller's.
 *
 * Read only files.  A target which exists and which the process may not write
 * (its mode, or a read only file system) is not replaced, because the
 * replacement by rename would succeed in a directory which can be written and
 * so would defeat the protection: file_save returns FILES_READ_ONLY and writes
 * nothing.  The caller asks the person and, to write anyway, sets
 * "write_anyway" in the file before the next file_save (the mode of the old
 * file is kept).  The flag is not cleared by file_save.
 */

#ifndef FILES_H
#define FILES_H

#include "buffer.h"

#include <stddef.h>
#include <sys/types.h>
#include <time.h>

enum files_status {
    FILES_OK,           /* Done. */
    FILES_NEW,          /* Opened: no such file; the buffer is empty. */
    FILES_ERROR,        /* Failed; the message says why. */
    FILES_CHANGED,      /* The file on the disk is not the one that was read. */
    FILES_NO_PATH,      /* There is no file name to write to. */
    FILES_PENDING,      /* A back end started the work; a message follows. */
    FILES_READ_ONLY     /* The file on the disk is not writable; see below. */
};

/* The policies of the backup (file_set_backup).  NONE makes none.  ONCE
 * makes NAME.bak before the first save of a session.  EVERY replaces NAME.bak
 * at every save.  NUMBERED keeps NAME.~1~, NAME.~2~ and so on, a new one at
 * every save, and no more than file_backup_keep of them (the oldest go). */
#define FILE_BACKUP_NONE 0
#define FILE_BACKUP_ONCE 1
#define FILE_BACKUP_EVERY 2
#define FILE_BACKUP_NUMBERED 3
#define FILE_BACKUP_KEEP 5
#define FILE_BACKUP_SCAN 1000

struct file_identity {
    int exists;
    dev_t device;
    ino_t inode;
    off_t size;
    struct timespec modified;
    /* The settings of a remote file, as it was read (item C178); a local
     * file leaves them zero.  "settings" is not zero when the other end
     * told them: the mode (with setuid, setgid and sticky), the owner and
     * the group by number, and whether the login user may write the file. */
    int settings;
    unsigned mode;
    unsigned long owner;
    unsigned long group;
    int writable;
};

struct file;

/*
 * Another back end for the files (the remote files of the module remote).
 * The hook which file_set_backend_hook installs is asked for every name given
 * to file_open and file_set_path; when it returns a back end, that back end
 * does the work instead of the local code, and a file which it has opened
 * keeps it in "backend" so that file_save and file_check_disk go to it too.
 * A back end may return FILES_PENDING when it has started work which ends
 * later (the message then says what was started).  Local files never use a
 * back end, and a successful local open or file_set_path puts the file back
 * on the local code.
 */
struct file_backend {
    enum files_status (*open)(void *context, struct file *file,
                              const char *path, char *message, size_t size);
    enum files_status (*set_path)(void *context, struct file *file,
                                  const char *path, char *message,
                                  size_t size);
    enum files_status (*save)(void *context, struct file *file, int force,
                              char *message, size_t size);
    /* Whether the file is still the one which was read (what the answers of
     * "identity" tell); may be NULL (the file is then taken to be as it
     * was). */
    enum files_status (*check)(void *context, const struct file *file,
                               char *message, size_t size);
    /*
     * The identity of the file on the other end, for the look at the files
     * (filewatch.h).  It never blocks.  Returns 0 and fills "now" when an
     * answer is there, 1 when one is being asked for (a later call gives
     * it), 2 when the file cannot be looked at now.  "id" is the number of
     * the buffer, and a new question is started only when "start" is not
     * zero.  May be NULL (the file is not looked at).
     */
    int (*identity)(void *context, struct file *file, int id, int start,
                    struct file_identity *now);
};

/* The answers of "identity" of a back end. */
#define FILE_WATCH_READY 0
#define FILE_WATCH_PENDING 1
#define FILE_WATCH_SKIP 2

typedef const struct file_backend *(*file_backend_select)(void *context,
                                                          const char *path);

/*
 * A second hook, for the file handlers which macros register (macro_core.h).
 * It is asked first; when it returns NULL the hook of file_set_backend_hook
 * is asked.  Each back end gets the context of the hook which chose it.  NULL
 * removes the hook.
 */
void
file_set_macro_backend_hook(file_backend_select select, void *context);

struct file {
    struct buffer *buffer;
    char *path;
    char *requested;        /* The name which a read in the background was
                             * started for while path is NULL, else NULL. */
    struct file_identity identity;
    int backup;
    int saved_once;
    int write_anyway;       /* Not zero: a read only file may be written. */
    const struct file_backend *backend;     /* NULL for a local file. */
    void *backend_context;
};

/*
 * The system calls which saving uses, so that a test can see their order and
 * make one fail.  The defaults are write, fsync, close, rename and link.
 */
struct file_ops {
    ssize_t (*write)(int fd, const void *bytes, size_t length);
    int (*fsync)(int fd);
    int (*close)(int fd);
    int (*rename)(const char *from, const char *to);
    int (*link)(const char *from, const char *to);
};


/* Use other system calls (a table which must stay valid), or the real ones
 * with NULL.  For tests. */
void
file_set_ops(const struct file_ops *ops);


/* The real system calls, to call from a table of a test. */
const struct file_ops *
file_real_ops(void);


/* Install the hook which chooses a back end by the name (NULL removes it). */
void
file_set_backend_hook(file_backend_select select, void *context);


/* A file with no path, for the buffer; backups on.  The buffer is not owned. */
void
file_init(struct file *file, struct buffer *buffer);


/* Free what the file owns (the path). */
void
file_release(struct file *file);


/* Set the policy of the backup (FILE_BACKUP_NONE to FILE_BACKUP_NUMBERED; any
 * other number means FILE_BACKUP_ONCE); returns the policy it had. */
int
file_set_backup(struct file *file, int on);


/*
 * Read the file at the path into the buffer.  A file which does not exist
 * gives an empty buffer and FILES_NEW, and the path is remembered all the
 * same.  A directory, a file which is not a regular file, a file which
 * cannot be opened or read, and a path which cannot be kept are an error
 * (FILES_ERROR) and change nothing: not the buffer, not the path.  The
 * buffer is not modified afterwards.
 */
enum files_status
file_open(struct file *file, const char *path, char *message, size_t size);


/*
 * Write the buffer to the path of the file (see the top of this file).  With
 * "force" zero the identity on the disk is checked first.  Success clears the
 * modified flag of the buffer and remembers the identity of what was written.
 */
enum files_status
file_save(struct file *file, int force, char *message, size_t size);


/* Write the file as file_save does, with "write_anyway" set as given for this
 * call only (the flag of the file is as it was afterwards). */
enum files_status
file_save_as_allowed(struct file *file, int force, int write_anyway,
                     char *message, size_t size);


/* Change the output name: the next save writes there, the identity is that
 * of a file which does not exist, and the first save starts again.  Fails (and
 * changes nothing) for a name which is empty, too long or a directory. */
enum files_status
file_set_path(struct file *file, const char *path, char *message, size_t size);


/* Whether the disk still has the file which was read or written. */
enum files_status
file_check_disk(const struct file *file, char *message, size_t size);


/* Whether the buffer has changes which are not saved. */
int
file_is_modified(const struct file *file);


/* How many of the files have changes which are not saved; the caller asks
 * "save changes?" before leaving when it is not zero. */
size_t
files_modified_count(const struct file *files, size_t count);


/*
 * The directory of the backups (the configuration key backup::dir).  With an
 * empty string, or NULL, a backup stands next to its file as NAME.bak.  With
 * a directory, every backup goes there, and the directory is made with the
 * mode 0700 (with its parents) at the first backup if it is missing.  The
 * name of a backup in the directory is NAME.HASH.bak: the name of the file
 * (cut to 120 bytes) and 16 hexadecimal digits made from the real path of the
 * file, so that two files with the same name in different places do not share
 * a backup.  The setting is for every file of the program.
 */
void
file_set_backup_dir(const char *directory);


/* How many numbered backups stay (1 to FILE_BACKUP_SCAN); a global setting. */
void
file_set_backup_keep(long keep);


long
file_backup_keep(void);


/* The directory of the backups; an empty string for none. */
const char *
file_backup_dir(void);


/* The name of the backup of a target: with no directory of the backups the
 * name and ".bak", else the path in that directory (see above).  Returns
 * nonzero if it does not fit. */
int
file_backup_name(const char *target, char *name, size_t size);

#endif
