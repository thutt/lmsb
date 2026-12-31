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

#include "args.h"

#include <stdio.h>
#include <string.h>


static const char help_text[] =
    "Usage: lmsb [OPTION]... [FILE]...\n"
    "Edit each FILE, in a buffer of its own, in a window of its own.  The\n"
    "first FILE is shown; the others are in the buffer list.  A FILE which\n"
    "is a directory is opened in dired.  Without FILE, start with an empty\n"
    "buffer.\n"
    "\n"
    "Options:\n"
    "  -h, --help    Print this text on standard output and exit.\n"
    "  --version     Print the version of lmsb and exit.\n"
    "  -R, --read-only\n"
    "                Show every FILE read only: the text cannot be changed.\n"
    "  --default-size\n"
    "                Start with the default window of 80 columns by 50 rows\n"
    "                and ignore the size saved in the configuration.\n"
    "  --ide[=PATH]  Start the control server for an IDE on the socket PATH\n"
    "                (default: LMSB_SOCKET, or a name in XDG_RUNTIME_DIR).\n"
    "  --            End of the options; a name after it is a file, even if\n"
    "                it begins with a dash.\n";

static const char short_usage[] =
    "Usage: lmsb [OPTION]... [FILE]...\n"
    "Try 'lmsb --help' for more information.\n";


const char *
args_help_text(void)
{
    return help_text;
}


const char *
args_short_usage(void)
{
    return short_usage;
}


static void
fail(char *error, size_t size, const char *what, const char *argument)
{
    if (size > 0) {
        snprintf(error, size, "lmsb: %s '%s'", what, argument);
    }
}


int
args_parse(int argc, char **argv, struct args *args, char *error,
           size_t size)
{
    int i;
    int options_done = 0;

    args->help = 0;
    args->version = 0;
    args->default_size = 0;
    args->read_only = 0;
    args->ide = 0;
    args->ide_path = NULL;
    args->file_count = 0;
    if (size > 0) {
        error[0] = '\0';
    }

    for (i = 1; i < argc; i++) {
        const char *argument = argv[i];

        if (options_done == 0 && strcmp(argument, "--") == 0) {
            options_done = 1;
        } else if (options_done == 0 &&
                   (strcmp(argument, "--help") == 0 ||
                    strcmp(argument, "-h") == 0)) {
            args->help = 1;
        } else if (options_done == 0 && strcmp(argument, "--version") == 0) {
            args->version = 1;
        } else if (options_done == 0 &&
                   (strcmp(argument, "--read-only") == 0 ||
                    strcmp(argument, "-R") == 0)) {
            args->read_only = 1;
        } else if (options_done == 0 &&
                   strcmp(argument, "--default-size") == 0) {
            args->default_size = 1;
        } else if (options_done == 0 && strcmp(argument, "--ide") == 0) {
            args->ide = 1;
        } else if (options_done == 0 && strncmp(argument, "--ide=", 6) == 0 &&
                   argument[6] != '\0') {
            args->ide = 1;
            args->ide_path = argument + 6;
        } else if (options_done == 0 && argument[0] == '-' &&
                   argument[1] != '\0') {
            fail(error, size, "unknown option", argument);

            return 1;
        } else if (args->file_count >= ARGS_MAX_FILES) {
            fail(error, size, "too many files; extra file", argument);

            return 1;
        } else {
            args->files[args->file_count] = argument;
            args->file_count++;
        }
    }

    return 0;
}
