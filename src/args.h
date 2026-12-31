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
 * The command line of lmsb: the options, the file to edit, and the texts of the
 * usage and error messages.  This module needs no display, so that it can be
 * tested alone.
 */

#ifndef ARGS_H
#define ARGS_H

#include <stddef.h>

/* The most names of files which the command line may give.  It is the
 * number of buffers which the editor holds. */
#define ARGS_MAX_FILES 200

struct args {
    int help;               /* Nonzero when --help or -h was given. */
    int version;            /* Nonzero when --version was given. */
    int default_size;       /* Nonzero when --default-size was given. */
    int read_only;          /* Nonzero when --read-only or -R was given. */
    int ide;                /* Nonzero when --ide was given. */
    const char *ide_path;   /* The socket of --ide=PATH, or NULL. */
    size_t file_count;      /* The number of names in files. */
    const char *files[ARGS_MAX_FILES]; /* The files to edit, in order. */
};


/*
 * Read the arguments in argv, which has argc entries, as main receives them.
 * The first entry is the name of the program and is not examined.  Every name
 * which is not an option is a file, in the order given, up to ARGS_MAX_FILES
 * of them.  An argument which is exactly "--" ends the options, so that a
 * file whose name begins with a dash can be named.
 *
 * Return zero when the arguments are good, and then fill in *args.  Return
 * nonzero when they are not, and then write a one line message, without a
 * line end, into the size bytes at error.  The message names the argument at
 * fault.
 */
int
args_parse(int argc, char **argv, struct args *args, char *error,
           size_t size);


/*
 * The text which --help prints: what lmsb does, how to start it, and the
 * options.  It ends with a line end.
 */
const char *
args_help_text(void);


/*
 * The short text which follows the message about a bad argument.  It ends
 * with a line end.
 */
const char *
args_short_usage(void);

#endif
