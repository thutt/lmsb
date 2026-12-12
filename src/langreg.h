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
 * The registry of languages: which language a file has, and the parameters
 * of a language (the package of the language) which are applied to a buffer
 * when the file is set up.
 *
 * The language of a file is found by the first rule which gives a language
 * that is known, in this order:
 *
 *   1. a modeline in the first or last five lines of the text;
 *   2. the configuration: lang::file::NAME for the whole file name, then
 *      lang::ext::EXTENSION for the extension;
 *   3. the data: the whole file name ("filenames"), then the globs
 *      ("patterns"; the glob with the most literal bytes wins, and the
 *      first language in the set wins a tie), then the extension
 *      ("extensions");
 *   4. the interpreter of a first line which starts with "#!".
 *
 * Inside one rule the first language of the set (the order of lang_set)
 * wins.  The details are in docs/LANGUAGE-DESIGN.txt.
 */

#ifndef LANGREG_H
#define LANGREG_H

#include "buffer.h"
#include "lang.h"

#include <stddef.h>

/* The rule which gave the language. */
enum lang_source {
    LANG_SOURCE_NONE,
    LANG_SOURCE_MODELINE,
    LANG_SOURCE_CONFIG_NAME,
    LANG_SOURCE_CONFIG_EXTENSION,
    LANG_SOURCE_FILENAME,
    LANG_SOURCE_PATTERN,
    LANG_SOURCE_EXTENSION,
    LANG_SOURCE_INTERPRETER,
    LANG_SOURCE_DEFAULT,
    LANG_SOURCE_CHOSEN
};


/* The word for a source, as the primitives give it ("modeline", "name",
 * "config-extension", "filename", "pattern", "extension", "interpreter",
 * "default", "chosen" and "none"). */
const char *
lang_source_name(enum lang_source source);


/* Where the configuration is asked: the value of a key, or NULL for none. */
typedef const char *(*lang_lookup)(void *context, const char *key);


/* Whether a glob (the characters * ? and [set]) matches the whole text. */
int
lang_glob_match(const char *pattern, const char *text);


/* How specific a glob is: the number of its bytes which are not wild. */
size_t
lang_glob_weight(const char *pattern);


/*
 * The language name which a modeline in the buffer gives (the forms are
 * "-*- mode: NAME -*-", "-*- NAME -*-", "vim: ft=NAME" with filetype and
 * syntax, and "lmsb: language=NAME" with lang).  Returns one and the name
 * in "name", or zero.
 */
int
lang_modeline(const struct buffer *buffer, char *name, size_t size);


/*
 * The interpreter of a first line "#!/path/to/prog" or "#!/usr/bin/env prog":
 * the base name, without a trailing version ("python3.11" is "python").
 * Returns one and the name, or zero.
 */
int
lang_interpreter(const struct buffer *buffer, char *name, size_t size);


/*
 * Whether a line is a rule of make, as a file of dependencies has it (what
 * gcc -MD writes): one or more targets which are file names (each has a "."
 * or a "/"), then a colon which is followed by a blank or by the end of the
 * line, and no ";" after it.  A line which starts with a blank, with "#", or
 * with a slash and a slash, a star or a plus (a comment) is not.
 */
int
lang_is_make_rule(const struct language *lang, const char *text,
                  size_t length);


/*
 * Whether the data of the language say "unless-first-line make-rule" and the
 * first line of the buffer is a rule of make, or "unless-first-line starts
 * WORD..." and the first line starts with one of the words: the language does
 * not fit the file then, whatever its name.
 */
int
lang_registry_excluded(const struct language *lang,
                       const struct buffer *buffer);


/*
 * Whether the line is the first line of a Prolog file: a comment which starts
 * with "%" and a blank (or "%%"), "/" and "*", a directive or a query (":-"
 * or "?-"), a clause with a neck (":-" or "-->") whose head starts with a
 * lower case letter, or a fact which starts with a lower case letter and
 * ends in a point without ";", braces and quotes.  A line with "$" or "@" is
 * never one.
 */
int
lang_is_clause_line(const struct language *lang, const char *text,
                    size_t length);


/*
 * The language whose data say "extensions-if-first-line clause EXT" for the
 * extension of the path, when the first line of the buffer is a clause line
 * or names an interpreter of the language; otherwise NULL.  It is stronger
 * than the other languages of the extension (pl: Prolog before Perl).
 */
const struct language *
lang_registry_by_first_line(const struct lang_set *set, const char *path,
                            const struct buffer *buffer);


/*
 * Whether a line is a preprocessor line which includes a header which the
 * language lists ("needs-first-lines include NAME..."): "#include" (with
 * blanks allowed) and then <NAME> or "NAME", where NAME, without the part
 * before its last slash, is a listed name, or starts with a listed directory
 * (a word which ends with a slash) and has something after it.  A path in
 * front of the name is allowed.
 */
int
lang_is_listed_include(const struct language *lang, const char *text,
                       size_t length);


/* The number of lines at the start of a file which are read for it. */
#define LANG_FIRST_LINES 100


/*
 * Whether the language is passed over for the buffer: it says
 * "unless-first-line make-rule" and the first line is a rule of make, or it
 * says "unless-first-line starts WORD..." and the first line starts with one
 * of the words, or it says "needs-first-lines include NAME..." and none of
 * the first lines is such an include.  A NULL buffer passes over nothing.
 */
int
lang_registry_passed_over(const struct language *lang,
                          const struct buffer *buffer);


/*
 * The language of a file by its name alone (the whole name, then the
 * extension), as the colors choose it: a language which needs lines of text
 * is taken first when the buffer has them, a language which is passed over
 * is skipped.  NULL when there is none.
 */
const struct language *
lang_registry_for_file(const struct lang_set *set, const char *path,
                       const struct buffer *buffer);


/* The language with the name, or an alias of it, with the case ignored. */
const struct language *
lang_set_find_name(const struct lang_set *set, const char *name);


/*
 * Find the language of a file.  "path" may be NULL or empty, "buffer" may be
 * NULL (no modeline or interpreter then), and "lookup" may be NULL.  The
 * rule which decided goes to "source" (it may be NULL); with no answer the
 * result is NULL and the source LANG_SOURCE_NONE.
 */
const struct language *
lang_registry_detect(const struct lang_set *set, const char *path,
                     const struct buffer *buffer, lang_lookup lookup,
                     void *context, enum lang_source *source);


/* ---- The parameters of a language ---- */

/*
 * The names of the parameters, which the data files and the configuration
 * (lang::NAME::PARAMETER) share: tabs, indent-width, use-tabs, indent-mode,
 * trim-on-save, the six indent numbers (indent-open-brace and the like),
 * word-chars and hook.
 */
extern const char *const lang_parameter_names[];
extern const size_t lang_parameter_count;


/* The value of a parameter as text; returns zero for an unknown name. */
int
lang_param_get(const struct language *lang, const char *key, char *value,
               size_t size);


/* Change a parameter.  Returns zero, or nonzero with a sentence in "error". */
int
lang_param_set(struct language *lang, const char *key, const char *value,
               char *error, size_t size);


/*
 * Apply every lang::NAME::PARAMETER which the lookup has to the languages of
 * the set.  Each key which is wrong adds a sentence to "notes" (a line each,
 * the text is cut to its size).  Returns the number of keys which were
 * wrong.
 */
size_t
lang_apply_config(struct lang_set *set, lang_lookup lookup, void *context,
                  char *notes, size_t size);


/* ---- Saving ---- */

/*
 * Remove the blanks at the end of the lines of the buffer, except those of
 * a line which ends inside a string.  Returns the number of lines changed.
 */
size_t
lang_trim_trailing(const struct language *lang, struct buffer *buffer);

#endif
