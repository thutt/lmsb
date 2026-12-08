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
 * The data of the help system: topics read from help files (the format is
 * in docs/HELP-DESIGN.txt), the lookup of a topic by name or by the command
 * it describes, the filter of the topic index, the links inside a text and
 * the history of the topics which were shown.  Nothing here needs a display
 * or the macro engine.
 *
 * A topic is known by its number, which counts from zero in the order of
 * the names (letters of different case are the same).  A number is good
 * until the topics are loaded again.  A topic which is given more than once
 * keeps the first title and the first group, and adds the rest.
 */

#ifndef HELP_H
#define HELP_H

#include <stddef.h>

#define HELP_LINE_MAX 80        /* The columns of a line of a help file. */
#define HELP_NAME_MAX 80        /* The bytes of the name of a topic. */
#define HELP_COMMAND_MAX 120    /* The bytes of the command of a topic. */

struct help_topic {
    char *name;         /* The name as it was first written. */
    char *key;          /* The name in lower case, one blank between words. */
    char *title;        /* One line, or empty. */
    char *group;        /* The name of the group topic, or empty. */
    char *search;       /* Lower case name, title and aliases for the filter. */
    char *text;         /* The body, every line ends in a line end. */
    size_t text_length;
    char **see;         /* The names of the related topics. */
    size_t see_count;
};

struct help_reference {
    char *key;          /* An alias or a command. */
    size_t topic;
};

struct help {
    struct help_topic *topics;
    size_t count;
    size_t capacity;
    struct help_reference *aliases;
    size_t alias_count;
    size_t alias_capacity;
    struct help_reference *commands;
    size_t command_count;
    size_t command_capacity;
    size_t *history;
    size_t history_count;
    size_t history_capacity;
    size_t history_at;
    int finished;
};


void
help_init(struct help *help);


/* Throw away every topic and the history. */
void
help_clear(struct help *help);


void
help_free(struct help *help);


/*
 * Read one help file from memory.  The label names the file in messages.
 * Returns zero, or nonzero with "label:line: text" in the error buffer; the
 * topics read before the line stay.  A topic which has the name of one that
 * is known adds its text to it.
 */
int
help_load(struct help *help, const char *label, const char *text,
          size_t length, char *error, size_t error_size);


/* Sort the topics and make the tables of the lookup; call it after the
 * last help_load.  The history is empty after it. */
void
help_finish(struct help *help);


size_t
help_count(const struct help *help);


/* The topic with the number, or NULL. */
const struct help_topic *
help_topic(const struct help *help, size_t number);


/* Write the name in lower case with one blank between words and none at the
 * ends.  Returns the length, which is zero for a name without letters. */
size_t
help_fold(const char *name, char *folded, size_t size);


/* The number of the topic with the name or the alias; returns nonzero if
 * there is none. */
int
help_find(const struct help *help, const char *name, size_t *number);


/* The topic of a command: for the whole command ("mark 3"), or else for
 * its first word.  Returns nonzero if there is none. */
int
help_for_command(const struct help *help, const char *command,
                 size_t *number);


/* The commands which a topic names, one at a time; returns nonzero when
 * there are no more (start with index 0). */
int
help_command_of(const struct help *help, size_t number, size_t index,
                const char **command);


/*
 * The topics which the typed text selects, most fitting first: every word
 * of the text must occur in the name, the title or an alias (case does not
 * matter).  The rank is 0 for a name equal to the text, 1 for a name which
 * starts with it, 2 for a name which holds it, 3 for the others; topics of
 * a rank are in the order of their names.  Writes at most "size" numbers and
 * returns how many topics fit.
 */
size_t
help_filter(const struct help *help, const char *text, size_t *numbers,
            size_t size);


/*
 * The page of a topic: its name, a line of equal signs, the title, the
 * group, the body and the list of related topics, as text of lines which
 * end in a line end.  The caller frees it.  NULL for a number which is no
 * topic.
 */
char *
help_page(const struct help *help, size_t number);


/*
 * Links.  A link is a topic name between double square brackets.  The column
 * counts from zero.  help_link_at finds the link which holds the column,
 * help_link_next the first link which starts at or after it, help_link_prev the
 * last one which starts before it.  Each gives nonzero if there is none;
 * otherwise "start" is the column of the first bracket and the name is
 * written to the buffer.
 */
int
help_link_at(const char *line, size_t column, size_t *start, char *name,
             size_t size);


int
help_link_next(const char *line, size_t column, size_t *start, char *name,
               size_t size);


int
help_link_prev(const char *line, size_t column, size_t *start, char *name,
               size_t size);


/*
 * The history of the topics shown.  A visit of the topic which is current
 * changes nothing; a visit of another topic drops what lies ahead and goes
 * to the end.  back and forward move the place and give the topic there;
 * they return nonzero at the ends.
 */
void
help_visit(struct help *help, size_t number);


int
help_back(struct help *help, size_t *number);


int
help_forward(struct help *help, size_t *number);


size_t
help_history_count(const struct help *help);


/* The topic at the place (0 is the oldest), or nonzero. */
int
help_history_get(const struct help *help, size_t place, size_t *number);


/* The place of the current topic; only good when the count is not zero. */
size_t
help_history_place(const struct help *help);

#endif
