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
 * The symbol list: the routines of a buffer found by rules which are data.  A
 * rule is a kind (function, class, def, procedure and so on: one word) and a
 * regular expression in the POSIX style of pattern.h; the first group of the
 * expression is the name.  Each line of the buffer is tried against the rules
 * in the order of the file, and the first rule which matches gives one entry
 * (kind, name, line).  A match whose group is empty or missing gives nothing.
 * A line which a rule of the kind "skip" matches has no entry (a keyword
 * before a parenthesis).
 *
 * The rules of a language are in the file lang/NAME.routines in a directory of
 * the macro path, next to NAME.lang:
 *
 *   # A comment.
 *   fold true
 *   rule KIND REGULAR-EXPRESSION
 *
 * A line which ends in a blank and a backslash goes on in the next line (the
 * blanks at the start of that line are dropped), so that long expressions fit
 * in a window.  A comment line does not continue.
 *
 * "fold true" makes the rules after it ignore the case of letters (for the
 * languages in which a keyword can be written in any case), "fold no" turns it
 * off again.
 *
 * "mask ROLE..." names the parts of a line which the rules do not see: the
 * roles comment, string and character (or none).  Without the line all
 * three are masked: a rule reads the line with these parts replaced by
 * blanks, so a definition in a comment, in a string, in POD or in a here
 * document is not listed.  A language whose rules name a string ("Acc" of
 * setClass of R) unmasks it by saying "mask comment".  The masking needs the
 * analysis of the language of the buffer; without it (a null "an") the
 * rules read the whole line.
 *
 * "join-same true" lists an entry once when the entry before it has the same
 * kind and name (the clauses of one predicate of Prolog follow each other);
 * "join-same false" is the default.
 *
 * Scope.  "container KIND..." names kinds (type: struct, class, namespace)
 * whose entry makes the next brace a scope of declarations, not of code, and
 * "outside-bodies KIND..." names kinds which are found only when no brace of
 * code is open: the functions of C are found at the top, in a namespace and
 * in a class, but a call over several lines in a function is not one.  The
 * braces are counted in the line as the rules see it, without the lines of
 * the preprocessor.  A rule of the kind scope makes no entry and opens a scope
 * (extern "C" {).  Without outside-bodies no brace is counted.
 *
 * A line with a bad rule is reported (the first one, with its number) and the
 * other rules stay in use.  A language with no file has no rules; the caller
 * falls back to the word scanner of lang.h.
 *
 * Cache.  The scan of a buffer is kept with the identity of the buffer, its
 * change counter and the name of the rule set, and is made again only when one
 * of them differs, so that asking twice for a large file reads it once.
 */

#ifndef SESSION_ROUTINES_H
#define SESSION_ROUTINES_H

#include "buffer.h"
#include "lang.h"
#include "pattern.h"

#include <limits.h>
#include <stddef.h>

#define SROUT_RULES_MAX 32
#define SROUT_KIND_MAX 24
#define SROUT_KEY_MAX 64
#define SROUT_NAME_MAX 120
#define SROUT_MESSAGE 160

struct srout_rule {
    char kind[SROUT_KIND_MAX];
    struct re_pattern *pattern;
};

#define SROUT_MASK_COMMENT 1
#define SROUT_MASK_STRING 2
#define SROUT_MASK_CHARACTER 4
#define SROUT_MASK_ALL 7
#define SROUT_KINDS_MAX 8

struct srout_rules {
    struct srout_rule rules[SROUT_RULES_MAX];
    size_t count;
    int fold;                   /* The rules which follow ignore the case. */
    int join_same;              /* A name which follows itself: once. */
    int mask;                   /* SROUT_MASK_...: the roles the rules skip. */
    char container[SROUT_KINDS_MAX][SROUT_KIND_MAX];
    size_t container_count;     /* Kinds whose next brace opens a scope. */
    char outside[SROUT_KINDS_MAX][SROUT_KIND_MAX];
    size_t outside_count;       /* Kinds found only outside bodies. */
};

struct srout_item {
    char kind[SROUT_KIND_MAX];
    char name[SROUT_NAME_MAX];
    size_t line;                /* From zero. */
};

struct srout_list {
    struct srout_item *items;
    size_t count;
};

/* The braces of a scanned line: "{" opens a scope of declarations when the
 * line before it asked for one ("pending"), else a body of code; "}" closes
 * the innermost.  "bodies" counts the bodies which are open. */
struct srout_scopes {
    unsigned char *stack;       /* One byte for each open brace: 1 is code. */
    size_t depth;
    size_t capacity;
    size_t bodies;
    int pending;
};

/*
 * A scan which can be stopped and go on: the state of the scan of one buffer
 * between two calls of srout_job_step.  It holds the next line, the braces
 * which are open, the entries found so far and the line buffer of the masks.
 * A job which finds that the buffer changed since its last step starts again
 * from the first line.
 */
struct srout_job {
    const struct buffer *buffer;
    unsigned long changes;      /* The change counter of the buffer. */
    size_t line;                /* The next line to read, from zero. */
    int started;
    struct srout_list list;     /* What was found so far. */
    size_t capacity;            /* Entries which the list has room for. */
    char *scratch;              /* The masked line. */
    size_t scratch_size;
    struct srout_scopes scopes;
    struct lang_routine_job words;  /* The scan by the words of a language. */
    int finished;               /* Every line is read (for the words). */
};

#define SROUT_SLOTS 64

/* The scan of one buffer for one rule set, whole or half way. */
struct srout_slot {
    const struct buffer *buffer;
    char key[SROUT_KEY_MAX];
    int valid;                  /* The list is whole and fresh. */
    int used;                   /* The slot holds something. */
    unsigned long changes;      /* The counter of the whole list. */
    unsigned long tick;         /* When the slot was last asked for. */
    struct srout_job job;       /* A scan under way, if not valid. */
    struct srout_list list;     /* The whole list, if valid. */
};

struct srout_cache {
    struct srout_slot slots[SROUT_SLOTS];
    unsigned long tick;
    unsigned long scans;        /* How many scans were made; for tests. */
};


void
srout_rules_init(struct srout_rules *rules);


void
srout_rules_free(struct srout_rules *rules);


/* Read the text of a rules file.  Returns the number of bad lines (the first
 * one is described in "message", which is empty when all is well); the good
 * rules are in use. */
int
srout_rules_parse(struct srout_rules *rules, const char *text, size_t length,
                  char *message, size_t size);


/* Find lang/NAME.routines in the directories and read it.  Returns zero when
 * it was read (bad lines or not), 1 when no directory has it. */
int
srout_rules_load(struct srout_rules *rules, char dirs[][PATH_MAX],
                 size_t dir_count, const char *language, char *message,
                 size_t size);


/* Scan every line of the buffer.  "an" is the analysis of the language of the
 * buffer, bound to it (or NULL): the roles of the bytes mask the line as the
 * rules ask.  Returns nonzero if memory is short. */
int
srout_scan(const struct srout_rules *rules, const struct buffer *buffer,
           struct lang_an *an, struct srout_list *list);


void
srout_list_free(struct srout_list *list);


void
srout_job_init(struct srout_job *job);


void
srout_job_free(struct srout_job *job);


/*
 * Read lines of the buffer until all are read or the clock of idle_now_ms
 * has passed "deadline_ms" (0 means no limit; the clock is read every few
 * lines).  With no rules (NULL) the routines are found by the words of the
 * language of the analysis "an", which must then not be NULL; the entries
 * have the kind "routine".  Returns 0 when the whole buffer is read (the
 * entries are in job->list), 1 when there is more, and -1 if memory is short.
 */
int
srout_job_step(struct srout_job *job, const struct srout_rules *rules,
               const struct buffer *buffer, struct lang_an *an,
               long long deadline_ms);


void
srout_cache_init(struct srout_cache *cache);


void
srout_cache_free(struct srout_cache *cache);


/* The list of the buffer for the rule set "key" (the name of the language),
 * from the cache when the buffer, its change counter and the key are the
 * same as at the last call.  NULL if memory is short. */
const struct srout_list *
srout_cache_get(struct srout_cache *cache, const struct srout_rules *rules,
                const char *key, const struct buffer *buffer,
                struct lang_an *an);


/*
 * Like srout_cache_get, but a scan which is not done goes on only until the
 * clock has passed "deadline_ms" (see srout_job_step).  Returns 0 when the
 * list of the buffer is whole (srout_cache_get has it at once), 1 when there
 * is more to read, and -1 if memory is short.  The next call, which may
 * come after other work, goes on where the scan stopped; if the buffer
 * changed meanwhile, the scan starts again.
 */
int
srout_cache_step(struct srout_cache *cache, const struct srout_rules *rules,
                 const char *key, const struct buffer *buffer,
                 struct lang_an *an, long long deadline_ms);


/* Forget the slots of the buffers which are not in the list "alive" (the
 * addresses of the buffers which exist), so that a new buffer which gets an
 * address of a closed one is not taken for it. */
void
srout_cache_prune(struct srout_cache *cache,
                  const struct buffer *const *alive, size_t count);


/* The index of the first routine whose line is after "line" (from zero), or
 * -1 for none; and of the last routine whose line is before it. */
long
srout_next(const struct srout_list *list, size_t line);


long
srout_prev(const struct srout_list *list, size_t line);

#endif
