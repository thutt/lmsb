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
 * What the prompt (prompt.h) and the status row keep of the completion of
 * names.  The choices themselves, the rules for the names of files, of
 * commands and of buffers, are the macro module complete
 * (macros/complete.cb), which the prompt asks through its services
 * (struct prompt_services).  Here are the list of choices which the prompt
 * shows, the text which they have in common, the expansion of a tilde and of
 * the variables in a name, and the name of a buffer in the status row.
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


/* A buffer to be matched.  "order" is zero for the buffer used last, one for
 * the one before, and so on.  "path" may be NULL or empty. */
struct complete_buffer {
    const char *name;
    const char *path;
    unsigned long order;
    int current;
};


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
