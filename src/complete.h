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
 * The completion of names, without any display: the code which the prompt
 * (prompt.h) uses for the names of files and directories, for the names of
 * commands and for the names of buffers.  Every function is pure: it reads
 * its arguments and the file system, and it writes only what it is given.
 *
 * Path names.  complete_path takes the text before the cursor and lists the
 * entries which complete it.  An entry is the whole text with the last name
 * completed, so that it can replace the text; a directory ends with a slash.
 * The part which the person typed is kept as typed: a leading tilde and the
 * variables are expanded only to find the directory (complete_expand), and
 * they stay in the text.  A relative name is relative to the working
 * directory of the process, which is the current directory of the editor
 * (the primitive set_cwd changes it).  Names which start with a dot are
 * listed only when the name typed starts with a dot, and "." and ".." are
 * never listed except that the name typed "." or ".." completes to "../".
 * A directory which cannot be read gives no entries and no error.  The case
 * of the letters typed matters unless "ignore_case" is not zero.
 *
 * Buffers.  complete_buffers ranks the buffers for the text typed: first the
 * buffers whose name starts with the text, then those whose name contains
 * it, then those whose file path contains it (so that "src/ma" finds
 * "main.c" of the directory src).  The letters are compared without regard
 * to case.  A buffer whose name is exactly the text comes before the others
 * of its class.  Among the other buffers of one class the current buffer
 * comes last and the others are in the order of use, the most recently used
 * first.
 */

#ifndef COMPLETE_H
#define COMPLETE_H

#include <stddef.h>

/* A list of choices.  "fold" is not zero when the letters of the choices are
 * to be compared without regard to case (completion_common). */
struct completion {
    char **items;
    size_t count;
    int fold;
};


void
completion_free(struct completion *completion);


/* Add a copy of the text with the suffix after it.  Returns nonzero if
 * memory is short. */
int
completion_add(struct completion *completion, const char *text,
               const char *suffix);


/*
 * The files and directories which complete the text, with the case of the
 * letters mattering and with files as well as directories.  See
 * complete_path.  Returns nonzero if memory is short.
 */
int
completion_files(const char *text, struct completion *completion);


/* The names of the array which start with the text, sorted, with none twice.
 * Returns nonzero if memory is short. */
int
completion_names(const char *text, char *const *names, size_t count,
                 struct completion *completion);


/* The length in bytes of the text which all choices start with (cut at the
 * start of a character); zero if there are no choices. */
size_t
completion_common(const struct completion *completion);


/*
 * Expand a leading "~" or "~/" to the home directory and every $NAME or
 * ${NAME} to the value of the variable.  A variable which is not set, and a
 * tilde when HOME is not set, stay as they are.  Returns nonzero if the
 * result does not fit in "size" bytes.
 */
int
complete_expand(const char *text, char *out, size_t size);


/*
 * The completion of a name on another computer (/ssh:HOST:/PATH, item C167)
 * is done by a function which the editor gives: it lists the directory of the
 * text and answers as complete_path does.  Without one a remote name has no
 * entries.
 */
typedef int (*complete_remote_fn)(void *context, const char *text,
                                  int dirs_only, int ignore_case,
                                  struct completion *completion);

void
complete_set_remote(complete_remote_fn function, void *context);


/*
 * The entries which complete the path in "text" (see the top).  With
 * "dirs_only" not zero only directories are listed.  The entries are sorted.
 * Returns nonzero if memory is short.
 */
int
complete_path(const char *text, int dirs_only, int ignore_case,
              struct completion *completion);


/* A buffer to be matched.  "order" is zero for the buffer used last, one for
 * the one before, and so on.  "path" may be NULL or empty. */
struct complete_buffer {
    const char *name;
    const char *path;
    unsigned long order;
    int current;
};


/* How a buffer matches the text typed. */
enum complete_class {
    COMPLETE_NONE = -1,
    COMPLETE_PREFIX = 0,
    COMPLETE_SUBSTRING = 1,
    COMPLETE_PATH = 2
};


enum complete_class
complete_buffer_class(const char *typed, const struct complete_buffer *buffer);


/*
 * Put the indexes of the buffers which match the text into "out" (room for
 * "count" of them), best first, and return how many there are.
 */
size_t
complete_buffers(const char *typed, const struct complete_buffer *buffers,
                 size_t count, size_t *out);


/*
 * The text which Tab puts into the line of a buffer prompt: the longest
 * start which the names of all the matching buffers whose name starts with
 * the text share, or the whole name when only one buffer matches at all.
 * "ranked" is the result of complete_buffers.  The text is empty when
 * there is nothing to add to what was typed.  Returns nonzero if the text
 * does not fit in "size" bytes.
 */
int
complete_buffer_text(const char *typed, const struct complete_buffer *buffers,
                     const size_t *ranked, size_t matches, char *out,
                     size_t size);


/*
 * The name which the status row shows for a buffer: "name" and, when the
 * directory of the file "path" is not the directory "cwd", the directory in
 * parentheses after two blanks ("main.c  (/home/me/other)").  A path which is
 * not absolute is taken relative to "cwd"; a buffer without a file (a NULL or
 * empty path) shows the name alone.  The text is cut to fit "size".
 */
void
complete_status_name(const char *name, const char *path, const char *cwd,
                     char *out, size_t size);

#endif
