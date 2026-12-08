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
 * The configuration of lmsb: a plain text file of "key = value" lines in the
 * directory of the user.  The format is described in docs/CONFIG-FORMAT.txt.
 * Nothing here knows of X, of the screen or of the macro engine.
 *
 * The file is read tolerantly.  A line which cannot be understood is kept
 * as it is and reported with its line number; a key which lmsb does not know is
 * kept and reported; neither stops the editor.  Writing the file again keeps
 * every comment, every blank line, every unknown key and the order of the
 * lines, and changes only the lines whose value was set.
 *
 * This file also holds the small helpers which the state file and the
 * recovery files share: quoting of text, a directory path made as "mkdir -p"
 * does, and the atomic write of a whole file through the file layer
 * (src/files.h), so that a crash or a failure cannot damage the old file.
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <limits.h>
#include <stddef.h>

#define CONFIG_PROBLEM_TEXT 200

enum config_status {
    CONFIG_OK,          /* Read, or written. */
    CONFIG_MISSING,     /* There is no such file: the configuration is empty. */
    CONFIG_ERROR        /* The file cannot be read, or written; see message. */
};

enum config_entry_kind {
    CONFIG_ENTRY_TEXT,  /* A blank line, a comment, or a line not understood. */
    CONFIG_ENTRY_VALUE  /* A line "key = value". */
};

struct config_entry {
    enum config_entry_kind kind;
    char *text;         /* The line as it is written to the file. */
    char *key;          /* For a value: its key, otherwise NULL. */
    char *value;        /* For a value: its value, otherwise NULL. */
    int line;           /* The line number in the file read, or zero. */
};

struct config_problem {
    int line;
    char text[CONFIG_PROBLEM_TEXT];
};

struct config {
    struct config_entry *entries;
    size_t count;
    size_t capacity;
    struct config_problem *problems;
    size_t problem_count;
    size_t problem_capacity;
    char path[PATH_MAX];    /* The file, or an empty string for none. */
    int modified;           /* A value was set since the load or the save. */
};


/* Make an empty configuration with no file. */
void
config_init(struct config *config);


/* Free everything the configuration owns. */
void
config_free(struct config *config);


/*
 * Find the file of the configuration.  "override" is the value of LMSB_CONFIG
 * (the path of the file itself) and "home" the value of HOME; either may be
 * NULL.  The first which is set (not empty) wins, in this order: the
 * override, "home/.lmsb/config".  Returns nonzero when none is set or the
 * path does not fit.
 */
int
config_default_path(const char *override, const char *home, char *path,
                    size_t size);


/*
 * Read the file into the configuration, which must be empty or just made, and
 * remember the path.  A file which does not exist gives an empty
 * configuration and CONFIG_MISSING.  Problems of the text are not errors: they
 * are collected (config_problem_count).  Only a file which exists and cannot
 * be read is CONFIG_ERROR, with a sentence in "message".
 */
enum config_status
config_load(struct config *config, const char *path, char *message,
            size_t size);


/* Read the configuration from text in memory.  Returns nonzero if memory is
 * short. */
int
config_parse(struct config *config, const char *text, size_t length);


/* The text of the file as it would be written, in a block from malloc, or
 * NULL if memory is short. */
char *
config_text(const struct config *config, size_t *length);


/* Write the file at the path of the configuration, with the directories
 * above it, atomically.  With no path this is CONFIG_ERROR. */
enum config_status
config_save(struct config *config, char *message, size_t size);


/* The problems found by the last config_parse or config_load. */
size_t
config_problem_count(const struct config *config);


const struct config_problem *
config_problem(const struct config *config, size_t index);


/* The value of a key (the last one if the file repeats it), or NULL. */
const char *
config_get(const struct config *config, const char *key);


enum config_set_result {
    CONFIG_SET_OK,
    CONFIG_SET_BAD_KEY,     /* The name of the key is not allowed. */
    CONFIG_SET_BAD_VALUE,   /* The value does not fit a key which lmsb knows. */
    CONFIG_SET_MEMORY
};

/*
 * Set the value of a key: the line of the last entry of the key changes, or a
 * line is added at the end.  A key which lmsb knows takes only a good value; a
 * key of any other name which is well formed is kept as an unknown key.
 */
enum config_set_result
config_set(struct config *config, const char *key, const char *value);


/* Typed reads.  Each gives the fallback when the key is missing or its value
 * is bad (not of the type, or outside the range of the key). */
const char *
config_string(const struct config *config, const char *key,
              const char *fallback);


long
config_int(const struct config *config, const char *key, long fallback);


double
config_number(const struct config *config, const char *key, double fallback);


int
config_bool(const struct config *config, const char *key, int fallback);


/*
 * The tab setting of a file extension (the key tabs::EXTENSION): "4" is an
 * interval, "5 9 13" is a list of columns.  Writes the numbers to "values"
 * (at most "max") and returns how many; zero when there is no setting or it
 * is bad.  One number is an interval; more are stops.
 */
size_t
config_tabs(const struct config *config, const char *extension,
            size_t *values, size_t max);


/* How many keys are unknown to lmsb, and the key at an index (NULL if none).
 * Each key is counted once. */
size_t
config_unknown_count(const struct config *config);


const char *
config_unknown_key(const struct config *config, size_t index);


/*
 * The size of the window in columns and rows of cells.  config_window_size
 * writes the saved size (window::columns and window::rows) to *columns and
 * *rows and returns 1; it writes the default size and returns 0 when
 * "ignore_saved" is not zero or when either value is missing or bad.  So the
 * saved size is used only when both numbers are good.
 */
int
config_window_size(const struct config *config, int default_columns,
                   int default_rows, int ignore_saved, int *columns,
                   int *rows);


/* Keep the size in the configuration; returns nonzero on a failure. */
int
config_set_window_size(struct config *config, int columns, int rows);


/* Whether lmsb knows the key. */
int
config_key_known(const char *key);


/* Whether the text is a good value for a key which lmsb knows (and for a key
 * which it does not know, always). */
int
config_value_good(const char *key, const char *value);


/* Quoting.  config_quote writes the bytes in double quotes, with the escapes
 * \\ \" \n \r \t and \xHH for the other control bytes, the byte 127 and, if
 * "ascii" is not zero, the bytes above 127.  It returns the length the whole
 * text needs, as snprintf does; the output is cut off, and always ends with a
 * NUL, when "size" is too small. */
size_t
config_quote(const char *bytes, size_t length, int ascii, char *out,
             size_t size);


/*
 * Read a quoted string which starts at text[0] (a double quote).  On success
 * return zero, set *value to a block from malloc (NUL terminated; its length
 * is in *value_length, and it may hold zero bytes) and *end to the byte after
 * the closing quote.  Return 1 for a text which is not a good quoted string,
 * and 2 if memory is short.
 */
int
config_unquote(const char *text, char **value, size_t *value_length,
               const char **end);


/* Make the directory and the ones above it which are missing.  Returns zero
 * on success, or an errno value. */
int
config_make_path(const char *directory);


/*
 * Write a whole file atomically through the file layer: the bytes go to a
 * temporary file next to the target, which is flushed and renamed over it, so
 * that the old file stays whole if anything fails.  The directories above the
 * target are made if they are missing.  Returns zero on success; otherwise a
 * sentence is written to "message".
 */
int
config_write_atomic(const char *path, const char *bytes, size_t length,
                    char *message, size_t size);


/* Read a whole file into a block from malloc (NUL terminated).  Returns zero
 * on success, one when the file does not exist, and two for any other
 * failure. */
int
config_read_file(const char *path, char **bytes, size_t *length);

#endif
