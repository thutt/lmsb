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
 * The error list: the errors, warnings and notes which a tool wrote, found
 * in its output line by line, with the file, line, column, kind and text of
 * each, and a current error which next, previous and first move.
 *
 * What a tool's output looks like is not in the code but in data files, one
 * for each tool (macros/tools/NAME.fmt), which error_parser_load reads.  A
 * file holds rules.  A rule has a regular expression (POSIX extended), says
 * which group of it is the file, the line, the column, the kind and the text,
 * and has an action:
 *
 *   emit    The line is an error: add it to the list.
 *   hold    The line is the first half of an error, which has its kind and
 *           text here and its place on a later line (the form of rustc).
 *   finish  The line is the place of the error which was held: add it.
 *   attach  The line gives the text of the last error which an "open" rule
 *           made (the last line of a Python traceback).
 *   enter   The line says that make went into a directory.
 *   leave   The line says that make left a directory.
 *
 * The syntax of the files is in docs/BUILD-DESIGN.txt.  The numbers of lines
 * and columns are those which the tool printed (from one).
 */

#ifndef ERRORS_H
#define ERRORS_H

#include <regex.h>
#include <stddef.h>

#define ERROR_RULES 64
#define ERROR_NAME 32
#define ERROR_GROUPS 10
#define ERROR_LINE_MAX 4096
#define ERROR_DIRECTORIES 32

enum error_kind {
    ERROR_KIND_ERROR,
    ERROR_KIND_WARNING,
    ERROR_KIND_NOTE
};

#define ERROR_KINDS 3

struct error_entry {
    char *file;             /* The name as the tool printed it, resolved. */
    size_t line;            /* From one; zero if the tool gave none. */
    size_t column;          /* From one; zero if the tool gave none. */
    enum error_kind kind;
    char *text;
    size_t output_line;     /* The line of the output, from zero. */
};

struct error_list {
    struct error_entry *entry;
    size_t count;
    size_t capacity;
    size_t position;        /* The current error counted from one, or 0. */
    size_t found[ERROR_KINDS];  /* Every one seen, also those not kept. */
};

enum error_action {
    ERROR_ACTION_EMIT,
    ERROR_ACTION_HOLD,
    ERROR_ACTION_FINISH,
    ERROR_ACTION_ATTACH,
    ERROR_ACTION_ENTER,
    ERROR_ACTION_LEAVE
};

struct error_rule {
    char tool[ERROR_NAME];
    char name[ERROR_NAME];
    enum error_action action;
    regex_t regex;
    int file;               /* The number of a group, or -1 for none. */
    int line;
    int column;
    int kind;
    int text;
    int directory;
    int fixed_kind;         /* An enum error_kind, or -1 for none. */
    int open;               /* An emitted error waits for an attach rule. */
};

struct error_parser {
    struct error_rule rule[ERROR_RULES];
    size_t rule_count;
    char *directory[ERROR_DIRECTORIES];
    size_t directory_count;
    char *base;
    char *prefix;           /* Put before a whole name (another computer). */
    int warnings_only;
    int held;
    enum error_kind held_kind;
    char *held_text;
    size_t open_index;      /* The entry which an attach rule completes. */
    int open_stored;        /* The open error is in the list. */
    int open_pending;       /* An open error is counted as a note. */
};


void
error_list_init(struct error_list *list);


void
error_list_free(struct error_list *list);


/* Remove every error and forget the counts. */
void
error_list_clear(struct error_list *list);


/* Add an error (copies the strings) and count it.  Returns nonzero if memory
 * is short. */
int
error_list_add(struct error_list *list, const char *file, size_t line,
               size_t column, enum error_kind kind, const char *text,
               size_t output_line);


/* Move to the next error.  Returns 1 if there is one, else 0 and nothing
 * changes.  From "no current error" it goes to the first. */
int
error_list_next(struct error_list *list);


/* Move to the previous error.  Returns 1 if there is one, else 0. */
int
error_list_previous(struct error_list *list);


/* Make the first error current.  Returns 1 if there is one, else 0. */
int
error_list_first(struct error_list *list);


/* The current error, or NULL. */
const struct error_entry *
error_list_current(const struct error_list *list);


/* The words for a kind: "error", "warning" or "note". */
const char *
error_kind_name(enum error_kind kind);


/*
 * Write the path in its plain form: no empty parts, no "." parts, and a part
 * followed by ".." taken out.  An absolute path stays absolute; a relative
 * one stays relative, with leading ".." parts kept; an empty result is ".".
 * Returns nonzero if the text does not fit.
 */
int
error_normalize_path(const char *path, char *result, size_t size);


void
error_parser_init(struct error_parser *parser);


void
error_parser_free(struct error_parser *parser);


/* Remove every rule. */
void
error_parser_clear_rules(struct error_parser *parser);


/*
 * Read the rules of a format file.  "name" is the name of the file, which
 * the message shows.  Returns zero, or nonzero with a sentence in "message"
 * which starts with "name:line:".  The rules read before the mistake stay.
 */
int
error_parser_load(struct error_parser *parser, const char *name,
                  const char *text, size_t length, char *message,
                  size_t size);


/*
 * Start a new output.  "base" is the directory which relative names are
 * resolved against (NULL for none) when make has not named another.  With
 * "warnings_only" the list keeps the warnings and nothing else (every one
 * is still counted).  Returns nonzero if memory is short.
 */
int
error_parser_start(struct error_parser *parser, const char *base,
                   int warnings_only);


/* Make every whole name of the output the name of a file on another computer:
 * the prefix (for example "/ssh:host:") goes in front of it.  Call it after
 * error_parser_start; NULL or an empty text takes the prefix away.  Returns
 * nonzero if memory is short. */
int
error_parser_set_prefix(struct error_parser *parser, const char *prefix);


/* Look at one line of the output (the number of the line is kept in the
 * errors it makes).  Returns nonzero if memory is short. */
int
error_parser_line(struct error_parser *parser, struct error_list *list,
                  const char *line, size_t output_line);

#endif
