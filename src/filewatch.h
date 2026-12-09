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
 * Files which change on disk while the editor has them open (a program such
 * as claude writes them).  Every FILEWATCH_INTERVAL_MS milliseconds the
 * editor compares the identity which each buffer with a file remembers (the
 * device, inode, size and modification time, files.h) with the disk.  A
 * buffer which has no changes of its own is read again, the cursor stays at
 * its line, and the message says "File changed on disk: reloaded NAME".  A
 * buffer which was changed in the editor asks "NAME changed on disk; reload
 * (y/n)?": y reads the file again and loses the changes, n keeps the text and
 * the question is not asked again until the file changes once more.  A file
 * which was removed is left alone.  Buffers without a file are not looked
 * at.  A remote file is looked at in the same way, through the shared
 * connection of its host: the other end is asked for the identity (size and
 * time) without waiting, and the answer is used at the next look (or at once
 * when it arrives, filewatch_collect).
 *
 * The time is given by the caller (the main loop gives the monotonic clock),
 * so that a test never waits.  See docs/TERMINAL-DESIGN.txt.
 */

#ifndef FILEWATCH_H
#define FILEWATCH_H

#include "files.h"

#include <stddef.h>

#define FILEWATCH_INTERVAL_MS 2000
#define FILEWATCH_DECLINED_MAX 200

struct editor;

struct filewatch_declined {
    int id;                         /* The buffer; zero for a free slot. */
    struct file_identity seen;      /* The disk state the person declined. */
};

struct filewatch {
    long long next;                 /* When the next look is due, in ms. */
    int started;
    struct filewatch_declined declined[FILEWATCH_DECLINED_MAX];
};


void
filewatch_init(struct filewatch *watch);


/*
 * Look at the buffers if the interval has passed since the last look (the
 * first call only sets the time).  Returns the number of buffers which were
 * read again.
 */
int
filewatch_poll(struct filewatch *watch, struct editor *editor,
               long long now_ms);


/* Look at the buffers now, whatever the time says.  Returns the number of
 * buffers which were read again. */
int
filewatch_check(struct filewatch *watch, struct editor *editor);


/* Look at the answers which the files of a back end (remote files) gave
 * since the last look, without asking again.  Returns the number of buffers
 * which were read again. */
int
filewatch_collect(struct filewatch *watch, struct editor *editor);


/* The milliseconds until the next look is due (zero when it is due now). */
int
filewatch_wait_ms(const struct filewatch *watch, long long now_ms);

#endif
