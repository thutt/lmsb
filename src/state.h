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
 * The session state of lmsb: what a person wants back at the next start in the
 * same project.  One state file belongs to each project directory.  The format
 * is described in docs/STATE-FORMAT.txt.  Nothing here depends on the buffer
 * list, the marks, the windows or the dialogs: the parts which are known
 * today (open files, bookmarks, the last place, search settings, histories,
 * the scrap) are plain data in this structure, and every other part is a
 * "section", a name with lines of text, which a module sets with
 * state_section_set before the state is saved and reads with
 * state_section_get after it is loaded.  The window layout is such a section
 * (named "windows").
 *
 * Numbers.  Lines and columns count from ONE here, as the macro language
 * counts them.  The paths in memory are whole paths; the file holds paths
 * relative to the project directory where they lie inside it.
 *
 * Safety.  The file is written atomically through the file layer
 * (config_write_atomic), is never given a history whose name says it holds a
 * secret (see state_name_secret), and is read tolerantly: a line which cannot
 * be understood is reported with its line number and skipped, and a section or
 * a line which lmsb does not know is kept and written again.
 */

#ifndef STATE_H
#define STATE_H

#include <limits.h>
#include <stddef.h>

#define STATE_VERSION 1
#define STATE_MAX_FILES 100
#define STATE_MAX_MARKS 100
#define STATE_MAX_HISTORY 200
#define STATE_MAX_HISTORIES 32
#define STATE_SCRAP_LIMIT 65536
#define STATE_PROBLEM_TEXT 200

enum state_status {
    STATE_OK,       /* Read, or written. */
    STATE_MISSING,  /* There is no state file: the state is empty. */
    STATE_ERROR,    /* The file cannot be read or written; see the message. */
    STATE_NEWER     /* The file has a newer version: it is not read, and not
                       to be overwritten (state_save refuses). */
};

/* A list of texts. */
struct state_list {
    char **items;
    size_t count;
    size_t capacity;
};

struct state_file {
    char *path;
    unsigned long top_line;
    unsigned long top_column;
    unsigned long line;
    unsigned long column;
};

struct state_mark {
    int number;
    char *path;
    unsigned long line;
    unsigned long column;
};

struct state_history {
    char *name;
    struct state_list entries;      /* The oldest first. */
};

struct state_section {
    char *name;
    struct state_list lines;
};

struct state_problem {
    int line;
    char text[STATE_PROBLEM_TEXT];
};

struct session_state {
    char *project;                  /* The project directory, or NULL. */
    int has_time;
    long long saved;                /* Seconds since 1970, when saved. */
    int newer;                      /* The file read had a newer version. */

    struct state_file *files;       /* The current file first. */
    size_t file_count;
    size_t file_capacity;

    struct state_mark *marks;
    size_t mark_count;
    size_t mark_capacity;

    int has_last;
    char *last_path;
    unsigned long last_line;
    unsigned long last_column;

    int has_search;
    char *search_pattern;
    char *search_replacement;
    int search_regex;
    int search_case;
    int search_block;
    int search_backward;

    struct state_history *histories;
    size_t history_count;
    size_t history_capacity;

    int has_scrap;
    char scrap_type[24];
    char *scrap_text;
    size_t scrap_length;
    int scrap_truncated;

    struct state_section *sections;
    size_t section_count;
    size_t section_capacity;

    struct state_problem *problems;
    size_t problem_count;
    size_t problem_capacity;

    size_t history_limit;           /* Lines in a history; 0 is the default
                                       STATE_MAX_HISTORY. */
};


void
state_init(struct session_state *state);


void
state_free(struct session_state *state);


/* Forget everything but the project directory and the problems list. */
void
state_clear(struct session_state *state);


/* Set the project directory (a copy).  Returns nonzero if memory is short. */
int
state_set_project(struct session_state *state, const char *directory);


/*
 * Find the project directory of a working directory: walk up from "start"
 * (a whole path) to the first directory which holds a marker, a directory
 * named ".b" or an entry named ".git"; with no marker the start itself is the
 * project.  Writes the directory to "project".  Returns nonzero if the path
 * does not fit.
 */
int
state_find_project(const char *start, char *project, size_t size);


/*
 * The path of the state file of a project: "override" (the value of LMSB_STATE;
 * NULL or empty for none) or "project/.b/session".  Returns nonzero if the
 * path does not fit.
 */
int
state_default_path(const char *project, const char *override, char *path,
                   size_t size);


/*
 * Read the file.  The state must be empty (state_init or state_clear).  A file
 * which does not exist gives STATE_MISSING; one which cannot be read gives
 * STATE_ERROR; one with a version above STATE_VERSION gives STATE_NEWER and
 * is not read.  Bad lines are not errors: they are added to the problems.
 */
enum state_status
state_load(struct session_state *state, const char *path, char *message,
           size_t size);


/* Read the state from text in memory (the same rules).  Returns nonzero if
 * memory is short. */
int
state_parse(struct session_state *state, const char *text, size_t length);


/* The parts of the state which state_text_parts writes.  The state directory
 * (docs/STATE-FORMAT.txt) writes the parts into different files. */
#define STATE_PART_HEADER 0x001u        /* The section session. */
#define STATE_PART_PROJECT 0x002u       /* The project path in the header. */
#define STATE_PART_FILES 0x004u         /* The list of open files. */
#define STATE_PART_PLACES 0x008u        /* The places of those files. */
#define STATE_PART_BOOKMARKS 0x010u     /* The bookmarks. */
#define STATE_PART_LAST 0x020u          /* The place last edited. */
#define STATE_PART_SEARCH 0x040u
#define STATE_PART_HISTORY 0x080u
#define STATE_PART_SCRAP 0x100u
#define STATE_PART_SECTIONS 0x200u      /* Sections of other modules. */
#define STATE_PART_ALL 0x3fdu           /* Every part but the project path. */


/* The text of the given parts (see above), in a block from malloc; NULL if
 * memory is short. */
char *
state_text_parts(const struct session_state *state, long long now,
                 unsigned int parts, size_t *length);


/* The text of the file, with the given time (seconds since 1970) as the time
 * of saving, in a block from malloc; NULL if memory is short. */
char *
state_text(const struct session_state *state, long long now, size_t *length);


/*
 * Write the state to the file, atomically, with the directories above it.
 * Sets the saved time to "now".  A state read from a newer version is never
 * written (STATE_NEWER).  A failure leaves the old file whole.
 */
enum state_status
state_save(struct session_state *state, const char *path, long long now,
           char *message, size_t size);


/* Whether two states hold the same data (the time of saving and the problems
 * are not compared). */
int
state_equal(const struct session_state *a, const struct session_state *b);


size_t
state_problem_count(const struct session_state *state);


const struct state_problem *
state_problem(const struct session_state *state, size_t index);


/* ---- The parts ---- */

/*
 * Note a file which is open: it goes to the front of the list (so the
 * current file is first) with its place, replacing an earlier entry of the
 * same path, and the list keeps STATE_MAX_FILES entries.  A zero line or
 * column becomes one.  Returns nonzero if memory is short.
 */
int
state_file_note(struct session_state *state, const char *path,
                unsigned long top_line, unsigned long top_column,
                unsigned long line, unsigned long column);


/* Remove a file from the list; returns nonzero if it was not there. */
int
state_file_drop(struct session_state *state, const char *path);


/* Set or clear bookmark "number" (0 to STATE_MAX_MARKS - 1).  Returns
 * nonzero for a number out of range or when memory is short. */
int
state_mark_set(struct session_state *state, int number, const char *path,
               unsigned long line, unsigned long column);


/* The bookmark, or NULL. */
const struct state_mark *
state_mark_get(const struct session_state *state, int number);


/* Returns nonzero if there was no such bookmark. */
int
state_mark_clear(struct session_state *state, int number);


/* The place last edited. */
int
state_last_set(struct session_state *state, const char *path,
               unsigned long line, unsigned long column);


/* The search settings: the pattern and replacement are texts (no NUL byte). */
int
state_search_set(struct session_state *state, const char *pattern,
                 const char *replacement, int regex, int case_sensitive,
                 int block, int backward);


/*
 * Whether a history name says that it holds secrets.  The names which contain
 * "pass", "secret", "token", "cred" or "auth" (in any case) do; they are not
 * written, not read and not accepted by state_history_add.
 */
int
state_name_secret(const char *name);


/* Whether the text is a good name of a history or section: one to 32 of the
 * characters a-z, 0-9, dot, dash and underscore. */
int
state_name_good(const char *name);


/*
 * Add an entry to the history of the name, as its newest.  An equal older
 * entry is removed first, an empty text is ignored, and the history keeps the
 * newest STATE_MAX_HISTORY entries.  Returns 0 on success, 1 for a bad name,
 * 2 for a secret name or a text with a line end, and 3 when memory is short.
 */
int
state_history_add(struct session_state *state, const char *name,
                  const char *text);


/* The history of a name, or NULL. */
const struct state_list *
state_history_get(const struct session_state *state, const char *name);


/* Set the scrap: its type is a short word (see state_name_good) and its text
 * any bytes, which are cut to STATE_SCRAP_LIMIT bytes at a character
 * boundary.  Returns nonzero for a bad type or when memory is short. */
int
state_scrap_set(struct session_state *state, const char *type,
                const char *bytes, size_t length);


/* Forget the scrap. */
void
state_scrap_clear(struct session_state *state);


/*
 * Sections of other modules.  A section is a name (see state_name_good) with
 * lines of text, which are not empty, do not begin with "[", do not end with
 * a blank and hold only the printable ASCII characters and tabs.  The
 * names session, files, marks, search, history and scrap belong to this
 * module and are refused.  Setting a section with no lines removes it.
 * Returns 0 on success, 1 for a bad or reserved name or a bad line, and 2
 * when memory is short.
 */
int
state_section_set(struct session_state *state, const char *name,
                  const char *const *lines, size_t count);


/* The section of a name, or NULL. */
const struct state_section *
state_section_get(const struct session_state *state, const char *name);

#endif
