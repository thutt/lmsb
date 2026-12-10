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
 * Languages: the data of a language and the one engine which uses it.
 *
 * A language is described by a plain text file (macros/lang/NAME.lang, the
 * format is in docs/LANGUAGE-DATA.txt).  This module reads such a file into a
 * struct language, and the engine works on a buffer with it: the scanner
 * which gives the role of every byte of a line (comment, string, character,
 * keyword, number, preprocessor) with a state which is carried from line to
 * line, the smart indent, the templates, the block slide and comment, the
 * matching of brackets, and the list of routines.  No language has code of
 * its own.  The primitives of the macro language which call all this are in
 * macro_lang.c.
 *
 * Numbering.  Like buffer.h, everything here counts lines, byte offsets and
 * screen columns from ZERO.  The primitives convert.
 *
 * The scanner is the base of syntax highlighting (item C27): lang_scan_line
 * is a plain function of the language, a state and one line.
 *
 * The code is in lang.c (the data, the scanner, the sets of languages) and
 * lang_edit.c (the engine on a buffer).
 */

#ifndef LANG_H
#define LANG_H

#include "buffer.h"

#include <stddef.h>

/* The roles of a byte of a line, as the scanner gives them. */
enum lang_role {
    LANG_NORMAL,
    LANG_COMMENT,
    LANG_STRING,
    LANG_CHARACTER,
    LANG_KEYWORD,
    LANG_NUMBER,
    LANG_PREPROCESSOR
};

/* The letters of the roles, in the order of the roles, as the primitive
 * line_roles gives them. */
#define LANG_ROLE_LETTERS ".cshknp"

enum lang_mode {
    LANG_MODE_NORMAL,
    LANG_MODE_BLOCK_COMMENT,
    LANG_MODE_STRING,
    LANG_MODE_LINE_COMMENT,
    LANG_MODE_REGION,
    LANG_MODE_HEREDOC,
    LANG_MODE_QUOTE     /* In a quoting operator or a pattern. */
};

/* What the scanner carries from the end of a line to the start of the next.
 * A zeroed state is the state at the start of a text. */
struct lang_state {
    enum lang_mode mode;
    size_t index;       /* Which block comment or string form is open. */
    size_t depth;       /* Nesting depth of a block comment or region. */
    int preprocessor;   /* The line before was a directive that goes on. */
    int inside;         /* Embedded code: between the tags of the code. */
    enum lang_mode outer_mode;  /* The state of the text around the tags. */
    size_t outer_index;
    int cut;            /* The text ends at a tag, not at a line end. */
    size_t sub;         /* Open parentheses of a subexpression in a string. */
    unsigned flags;     /* A quoting operator or here document. */
    unsigned char open;     /* The bracket which nests in a quote, or 0. */
    unsigned char close;    /* The delimiter which ends the quote. */
    unsigned char escape;   /* An escape byte which the file chose, or 0. */
    unsigned char separator;    /* The same for the command separator. */
    unsigned char waiting;      /* Here documents which come after. */
    unsigned char value;        /* The code so far ends in a value. */
    unsigned char tag;          /* A start tag is open at the line end: 1,
                                 * or 2 for an element without end tag. */
    unsigned char parameter;    /* The parameter byte of SETDOS, or 0. */
    unsigned char off;          /* What SETDOS /X switched off. */
    unsigned char next_flags[3];
    size_t next_hash[3];
};

/* What the file can switch off (struct lang_state, off). */
#define LANG_OFF_VARIABLES 1u
#define LANG_OFF_SEPARATOR 2u
#define LANG_OFF_QUOTES 4u
#define LANG_OFF_ESCAPE 8u

/* The flags of a here document (struct lang_state, flags). */
#define LANG_HEREDOC_INDENT 1u      /* The closing word may be indented. */
#define LANG_HEREDOC_INTERPOLATE 2u /* Variables inside are marked. */
#define LANG_HEREDOC_BLOCK 4u       /* A text block, "index" says which. */
#define LANG_HEREDOC_ARGUMENTS 8u   /* The line of a format with values. */

/* The marks of a byte which lang_scan_marks gives. */
#define LANG_MARK_HOST 1    /* Outside the tags of embedded code. */
#define LANG_MARK_CODE 2    /* Code inside a string. */

enum lang_indent_mode {
    LANG_INDENT_NONE,
    LANG_INDENT_REGULAR,
    LANG_INDENT_SMART
};

#define LANG_NAME 32
#define LANG_MARK 12        /* The longest comment or quote mark. */
#define LANG_WORD 24        /* The longest word which the engine keeps. */
#define LANG_TEMPLATE_LINES 24
#define LANG_MAX_PAIRS 40

/* A sorted set of words (or symbols), for the lists of the data. */
struct lang_words {
    char **items;
    size_t count;
    size_t capacity;
    int sorted;
};

struct lang_block_comment {
    char open[LANG_MARK];
    char close[LANG_MARK];
    int nested;
    int directive;      /* The role is directive, not comment ({$ ... }). */
    int column1;        /* Both marks fit only at the start of a line. */
    int keep;           /* The indent leaves the lines inside alone. */
};

/* A region of the role directive which starts with a mark and ends at a
 * closing mark which is not in a string: the attribute of Rust, the pragma
 * of Ada.  With a "nest" byte the regions inside count. */
struct lang_region {
    char open[LANG_MARK];
    char close[LANG_MARK];
    int nest;
    int attribute;      /* Only for the colors, where a name starts. */
};

/* A string or character form.  "escape" is the escape byte or zero. */
struct lang_quote {
    char open[LANG_MARK];
    char close[LANG_MARK];
    int escape;
    int multiline;
    int raw;
    int wrapped;        /* An escape also starts the line which goes on. */
    int verbatim;       /* Opens at the end of a line, closes at a start. */
    int doubled;        /* The closing mark twice does not close. */
    int variables;      /* Variables inside have their own role. */
    size_t max;         /* A character: the most bytes between the quotes. */
    int tick;           /* A character: not after a word byte or ")". */
    int interpolate;    /* The byte which starts a variable, or zero. */
    char subexpression[LANG_MARK];  /* "$(": code up to the ")". */
    int format;         /* The byte which in a hole starts plain text. */
    int repeat;         /* The mark may be longer; the end is as long. */
    int dashes;         /* Dashes before the last byte of the mark. */
    int regex;          /* A pattern /x/ where no value stands before. */
    int nested;         /* The brackets of the mark inside count (q{x{y}}). */
    int code;           /* A character with no closing mark (0'c). */
};

/* A pair of brackets or of words (begin and end).  A pair with "block" set
 * indents what it holds by one step; the others (parentheses) align. */
struct lang_pair {
    char open[LANG_WORD];
    char close[LANG_WORD];
    int is_word;
    int block;
    int markup;         /* The pair of tags of a markup language. */
};

struct lang_align {
    char word[LANG_WORD];
    struct lang_words openers;
    int block_end;      /* The word ends a block which the openers start. */
};

struct lang_suffix {
    char word[LANG_WORD];
    struct lang_words follow;
};

/* A block of text which a word opens and a word closes (TEXT and ENDTEXT of
 * 4NT, format of Perl). */
struct lang_text_block {
    char open[LANG_MARK];
    char close[LANG_MARK];
    int last;           /* The byte which ends the opening line, or 0. */
    char fields[4];     /* Bytes after which a line of values comes. */
};

/* The rules which are a word and a list of words (docs/LANGUAGE-DATA.txt,
 * "Conditions on block words" and "Statements over lines"). */
enum lang_rule {
    LANG_OPENS_NOT_AFTER,       /* opens-not-after */
    LANG_OPENS_NOT_BEFORE,      /* opens-not-before */
    LANG_OPENS_ONLY_WITH,       /* opens-only-with */
    LANG_OPENS_ONLY_IN,         /* opens-only-in */
    LANG_OPENS_SECTION,         /* opens-section */
    LANG_CLOSES_WITH,           /* closes-with */
    LANG_HEADER,                /* header */
    LANG_GOES_ON_WITH,          /* goes-on-with */
    LANG_ALIGN_DECLARATION,     /* align-declaration */
    LANG_LEVEL_WITH,            /* level-with */
    LANG_RULE_KINDS
};

/* The entries of one kind of rule. */
struct lang_rules {
    struct lang_align *items;
    size_t count;
};

struct lang_template {
    char name[LANG_WORD];
    char *lines[LANG_TEMPLATE_LINES];
    size_t count;
};

/*
 * The indent numbers of the original (item P02), each a switch of two values.
 * The first three are for languages with braces (C), the last four for
 * languages with BEGIN and END (Pascal, Modula-2); the names of the
 * parameters are in lang_indent_flag_names.  A language which sets none has
 * them all false.
 */
enum lang_indent_flag {
    LANG_INDENT_OPEN_BRACE,         /* An own-line "{" goes with the code. */
    LANG_INDENT_CLOSE_BRACE,        /* A "}" goes with the code. */
    LANG_INDENT_FUNCTION_BRACES,    /* The braces of a function too. */
    LANG_INDENT_BEGIN_END,          /* BEGIN and END go with the code. */
    LANG_INDENT_BLOCK_CONTENTS,     /* The contents are one more than BEGIN. */
    LANG_INDENT_BLOCK_END,          /* END goes with the contents (Modula-2). */
    LANG_INDENT_DECLARATIONS,       /* The declarations are indented. */
    LANG_INDENT_FLAG_COUNT
};

extern const char *const lang_indent_flag_names[LANG_INDENT_FLAG_COUNT];

/*
 * The brace styles of the configuration editor (item C174).  The style gives
 * the three brace indent numbers and the place of the braces in the
 * templates: "default" leaves both as the data of the language says (the
 * numbers of the original editor, braces at the end of the line), "knr" puts
 * the braces at the end of the line and keeps the code at the level of its
 * statement, "allman" puts every brace on a line of its own at the level of
 * its statement, and "whitesmiths" puts it on a line of its own, indented as
 * the code which it encloses.
 */
enum lang_brace_style {
    LANG_BRACE_DEFAULT,
    LANG_BRACE_KNR,
    LANG_BRACE_ALLMAN,
    LANG_BRACE_WHITESMITHS,
    LANG_BRACE_STYLE_COUNT
};

/* The classes whose color a person may choose for a language, in the order of
 * the names comment, string, character, keyword, number and preprocessor. */
enum lang_color_class {
    LANG_CLASS_COMMENT,
    LANG_CLASS_STRING,
    LANG_CLASS_CHARACTER,
    LANG_CLASS_KEYWORD,
    LANG_CLASS_NUMBER,
    LANG_CLASS_PREPROCESSOR,
    LANG_CLASS_COUNT
};

#define LANG_COLOR_TEXT 16      /* "#rrggbb" and the NUL, with room. */

/* The lines of a template after a brace style was applied. */
#define LANG_BRACE_LINES 80
#define LANG_BRACE_LINE_WIDTH 160

struct lang_brace_lines {
    char text[LANG_BRACE_LINES][LANG_BRACE_LINE_WIDTH];
    const char *line[LANG_BRACE_LINES];
    size_t count;
};

/*
 * Apply a brace style (an enum lang_brace_style) to the lines of a template,
 * which have the form of lang_template: some leading ">" for the steps of the
 * indent and then the text.  The result goes to "out"; the lines of the
 * original, which stay as they are for the styles default and knr, are
 * pointed to and not copied.  A line has at most 160 bytes and there are at
 * most 80.
 */
void
lang_brace_apply(int style, char *const *in, size_t count,
                 struct lang_brace_lines *out);

extern const char *const lang_brace_style_names[LANG_BRACE_STYLE_COUNT];
extern const char *const lang_class_names[LANG_CLASS_COUNT];

/* The name of the language which has no syntax highlighting at all. */
#define LANG_PLAIN_NAME "text"

/* The example of a language for the configuration editor (item C179): at
 * most this many lines of at most this many bytes, in the form of the lines
 * of a template (a ">" for each step of the indent, then plain code). */
#define LANG_SAMPLE_LINES 14
#define LANG_SAMPLE_WIDTH 64


struct language {
    char name[LANG_NAME];
    char *title;
    struct lang_words extensions;
    struct lang_words filenames;
    struct lang_words patterns;     /* Globs of the file name (registry). */
    struct lang_words interpreters; /* Names after #! (registry). */
    struct lang_words aliases;      /* Other names for modelines. */
    struct lang_words first_line_extensions;    /* Only for a clause line. */
    size_t indent_width;        /* The indent step, zero: the tab interval. */
    int trim_on_save;           /* Remove trailing blanks when saving. */
    int brace_styles;           /* Nonzero: the person may choose a style. */
    int brace_style;            /* An enum lang_brace_style. */
    /* The color of a class which the person chose, "#rrggbb", or empty. */
    char class_color[LANG_CLASS_COUNT][LANG_COLOR_TEXT];
    /* The lines of the example of the configuration editor (item C179). */
    char sample[LANG_SAMPLE_LINES][LANG_SAMPLE_WIDTH];
    size_t sample_count;
    int indent_flag[LANG_INDENT_FLAG_COUNT];  /* The indent numbers. */
    char *hook;                 /* A macro run after the file is set up. */
    int case_sensitive;
    size_t tabs;                /* The tab interval (3: columns 1, 4, 7). */
    size_t *tab_columns;        /* Tab stops from zero, if the data lists. */
    size_t tab_column_count;
    int use_tabs;
    enum lang_indent_mode indent_mode;
    char *word_chars;

    struct lang_words line_comments;
    struct lang_block_comment *block_comments;
    size_t block_comment_count;
    struct lang_quote *strings;
    size_t string_count;
    struct lang_quote *characters;
    size_t character_count;
    struct lang_region *regions;
    size_t region_count;
    char character_codes[8];    /* Marks of #13 and ^A codes, or empty. */
    char number_prefix[8];      /* Bytes which start a number ($FF). */
    char number_chars[8];       /* Bytes besides words in a number (#). */
    char exponent_letters[8];   /* Letters before the sign of an exponent. */
    int preprocessor;           /* The byte which starts a directive, or 0. */
    int continuation;           /* A byte at the end that goes on, or zero. */
    int fields;                 /* Nonzero: lines are two fields. */
    int field_head;             /* The role of the first field. */
    int field_tail;             /* The role of the rest of the line. */
    int cells;                  /* Nonzero: lines are cells (see lang.c). */
    int cell_text;              /* The role of a cell of text. */
    int cell_title;             /* The role of a line without a key. */
    struct lang_words keywords;

    /* Words which make their line a directive, and the unsized based
     * numbers ('hFF): the prefix byte, the base letters, the sign letters
     * and the digits which stand alone ('x). */
    struct lang_words directive_lines;
    char based_prefix[2];
    char based_letters[20];
    char based_signs[4];
    char based_fill[8];

    char sigils[8];             /* Bytes which take the punctuation after. */
    int comment_start;          /* A line comment only starts a command. */
    char escapes[8];            /* Bytes which take the next byte away. */
    /* Operators which quote text (m/x/, s{x}{y}, qw(x y)): the words with
     * one part, those with two, and the words after which "/" starts a
     * pattern.  With no word of the last list "/" never does. */
    struct lang_words quote_words;
    struct lang_words quote_pairs;
    struct lang_words regex_words;
    /* A here document: the mark which starts it, the byte which after the
     * mark lets the closing word be indented (zero if none), and whether the
     * closing word may be indented and followed by code (PHP). */
    char heredoc_open[LANG_MARK];
    int heredoc_indent;
    int heredoc_follow;
    int heredoc_interpolate;
    int heredoc_quoted;         /* A quoted word may hold any byte. */
    int heredoc_queue;          /* Several of one line follow each other. */
    char heredoc_close[LANG_MARK];  /* The mark after the closing word. */
    char attribute_marks[4];    /* A word after one of these is a directive. */
    char character_name[LANG_MARK]; /* The mark of #\a and #\Space, or empty. */
    char symbol_marks[4];       /* A symbol after one of these has a role. */
    int symbol_roles[4];        /* The role of the symbol of each mark. */
    size_t symbol_mark_count;
    int unless_make_rule;       /* Not for a file whose first line is a rule. */
    int needs_include;          /* Only for a file which includes a header. */
    /* The first line of a file starts with one of these: not this language. */
    struct lang_words unless_starts;
    /* The headers (names, or directories which end with a slash) one of whose
     * includes the first lines must hold, for this language. */
    struct lang_words include_names;
    /* Forms of lang_forms.c (docs/LANGUAGE-DATA.txt). */
    int quote_multiline;
    int regex_after_word;
    char once[4];               /* Delimiters of a pattern like ?x?. */
    struct lang_words once_words;
    struct lang_words quote_literal;
    struct lang_words quote_patterns;
    struct lang_words quote_list;
    struct lang_words quote_names;
    char variables[4];          /* The sigils of variables in strings. */
    int variables_role;
    char key_mark[4];           /* "=>": a word before it is a name. */
    struct lang_text_block *text_blocks;
    size_t block_count;
    int percent;                /* The mark of a DOS variable, or 0. */
    int delayed;                /* The second mark (!NAME!), or 0. */
    int percent_role;
    struct lang_words separators;
    int jp4nt;                  /* Whether the batch rules of 4NT apply. */
    int jp4nt_separator;        /* Their command separator, or 0 for none. */
    unsigned revision;          /* Counts changes which alter a scan. */
    struct lang_words escape_marks;
    struct lang_align *afters;  /* A command follows the word. */
    size_t after_count;
    struct lang_words condition_words;
    struct lang_words condition_prefix;
    struct lang_words condition_unary;
    struct lang_words condition_binary;
    struct lang_words label_words;
    struct lang_words label_colon_words;
    struct lang_words text_commands;
    struct lang_words text_command_words;
    struct lang_words setting_commands;
    int setting_separator;
    int setting_escape;
    int setting_parameter;      /* The option which sets the byte of %$. */
    int setting_off;            /* The option which switches things off, */
    char off_digits[4][4];      /* and its digits for each of them. */
    struct lang_words modifier_words;   /* "... } if x;" goes on. */
    int label_lines;            /* "NAME:" alone ends a statement. */
    struct lang_words chain_words;
    /* Code embedded in other text: the closing tag and the opening tags. */
    char embed_close[LANG_MARK];
    struct lang_words embed_open;
    struct lang_words embed_not;    /* Marks which open no code ("<?xml"). */
    /* The language of the text outside the tags, by name and, after the
     * languages are linked, by pointer (owned by the set). */
    char outer_name[LANG_NAME];
    const struct language *outer;

    /* After these marks, and after these words, a word is a name and no
     * keyword (->, function). */
    struct lang_words member_marks;
    struct lang_words name_after;
    int comment_not_in_word;    /* "x#y" is a word, not a comment. */
    char number_break[8];       /* Word bytes which end a number ("-"). */
    int word_numbers;           /* A word is a number only as a whole. */
    char routine_skip[8];       /* Bytes before the name of a routine. */
    /* Tokens which at the end or the start of a line make it go on. */
    struct lang_words continue_after;
    struct lang_words continue_after_value;
    struct lang_words continue_before;
    struct lang_words continue_aligned; /* Of these, in parentheses. */

    struct lang_pair pairs[LANG_MAX_PAIRS];
    size_t pair_count;
    struct lang_suffix *suffixes;
    size_t suffix_count;
    int markup;
    struct lang_words void_elements;

    struct lang_words indent_after_end;
    struct lang_words indent_after_start;
    struct lang_words dedent_after_start;
    struct lang_words outdent_words;
    struct lang_words control_words;
    struct lang_words statement_end;
    struct lang_align *aligns;
    size_t align_count;
    struct lang_align *middles;
    size_t middle_count;
    struct lang_align *matches;     /* block-match: by the indent of lines. */
    size_t match_count;
    struct lang_words indent_after_unmatched;
    struct lang_rules rules[LANG_RULE_KINDS];
    int labels;                 /* "name :" before a line is skipped. */
    struct lang_words bare_words;       /* opens-not-in-brackets */
    struct lang_words hanging_blocks;   /* hanging-block */
    struct lang_words header_body;      /* header-body */
    struct lang_words goes_on;          /* goes-on */
    struct lang_words clause_words;     /* clause-words */
    struct lang_words opens_part;       /* opens-part */
    struct lang_words skip_closed;      /* align-skip-closed */
    struct lang_words align_first;      /* align-first */
    struct lang_words body_chain;       /* body-chain */
    struct lang_words nested_blocks;    /* nested-blocks */
    struct lang_words comma_level;      /* comma-level */
    int continuation_indent;    /* 2: at the top level too. */
    struct lang_words electric;
    int comment_block;          /* Comment a block of lines as a block. */

    /* Directives which are indented as code ("region"). */
    struct lang_words directives_indented;
    /* After these tokens a leading operator starts no continuation, and
     * after a line which starts with one of the others it stays level. */
    struct lang_words continue_not_after;
    struct lang_words continue_level_after;
    int control_bare;           /* A body follows only a bare condition. */
    int control_in_brackets;    /* "[ for (x)": the body is a step in. */
    int control_anywhere;       /* "x = if (y)": the body is a step in. */
    int string_statements;      /* A string of lines keeps a statement. */
    struct lang_words list_after;   /* ": a," starts a list of lines. */
    struct lang_words declare_words;    /* var, const, type: declarations. */
    struct lang_words header_words;     /* program, unit, MODULE. */
    struct lang_words begin_words;      /* begin: the body of a routine. */
    size_t continue_width;          /* Columns after those of the list, */
    struct lang_words continue_wide;    /* which are these tokens. */
    char line_string[LANG_MARK];    /* A string which is a line (Zig). */

    struct lang_words template_keys;
    struct lang_template *templates;
    size_t template_count;

    size_t code_column;         /* Column of indent level zero, from one. */
    size_t text_end;            /* The last column of text, or zero. */
    size_t sequence_end;        /* The last column of the number area. */
    size_t comment_column;      /* Fixed form comment mark column, or zero. */
    char comment_marks[8];

    struct lang_words routine_words;
    struct lang_words routine_exclude;
    int routine_c;
    size_t routine_min_depth;
    size_t routine_max_depth;
    int routine_scope;          /* Names may hold "::" and "~". */
    int routine_no_receiver;    /* "fn (" starts no name (Zig). */
    struct lang_words routine_not_after;    /* "new T()" is no routine. */
};


/* ---- Reading and freeing the data ---- */

/*
 * Parse the text of a data file.  Returns a language from malloc, or NULL
 * when the text is wrong (or memory is short): a sentence with the line
 * number is then written to "error".  The text need not end in a newline.
 */
struct language *
lang_parse(const char *text, size_t length, char *error, size_t size);


void
lang_free(struct language *lang);


/*
 * A set of languages read from the files NAME.lang of the directories
 * DIR/lang, in order; a name which was read before is not read again.
 * A file which does not parse
 * is skipped, and its error is kept.
 */
struct lang_set {
    struct language **items;
    size_t count;
    size_t capacity;
    char errors[512];
};


void
lang_set_init(struct lang_set *set);


void
lang_set_free(struct lang_set *set);


/* Read the data files of one directory ("dir" is the directory DIR/lang). */
void
lang_set_scan(struct lang_set *set, const char *dir);


/* Add a language (the set owns it).  Returns nonzero if the name is known
 * already or memory is short; the language is then freed. */
int
lang_set_add(struct lang_set *set, struct language *lang);


const struct language *
lang_set_find(const struct lang_set *set, const char *name);


/* The language of a file name, by its extension or its whole name; NULL if
 * none. */
const struct language *
lang_set_for_file(const struct lang_set *set, const char *name);


/* ---- Words ---- */

int
lang_words_has(const struct lang_words *words, const char *text, size_t length,
               int case_sensitive);


/* ---- Tabs ---- */

/* The first tab stop after the column, by the data of the language: the
 * same stops as lang_apply_tabs gives a buffer. */
size_t
lang_next_tab_stop(const struct language *lang, size_t column);


/* Set the tab stops of a buffer to those of the language, and its setting
 * of use_tab_char to the opposite of use-tabs of the language (Tab inserts
 * blanks when use-tabs is false).  A later call of use_tab_char changes the
 * buffer again. */
void
lang_apply_tabs(const struct language *lang, struct buffer *buffer);


/* ---- The scanner ---- */

/* Where the text of a line starts after the number area of a fixed form
 * language (the data word sequence-end): a byte offset, zero for the others.
 */
size_t
lang_code_offset(const struct language *lang, const char *text,
                 size_t length);


/*
 * The classes which the highlight of a language can give to a byte, as a set
 * of bits: the bit of the class "c" (enum lang_color_class) is "1 << c".  The
 * set is worked out from the data of the language (the marks of comments, the
 * quotes, the keywords and so on) and is empty for the language of plain
 * text, which is not highlighted.
 */
unsigned
lang_classes(const struct language *lang);


/*
 * Whether the line is a comment of the fixed form: its mark column holds one
 * of the comment marks (the data word comment-column).  Such a line is
 * all comment, and its columns must not be changed by an indent or a
 * comment key.
 */
int
lang_column_comment(const struct language *lang, const char *text,
                    size_t length);


/*
 * Scan one line.  "state" is the state at the start of the line and is
 * changed to the state at its end.  "roles" has one entry for each byte of
 * the line, and may be NULL if only the state is wanted.
 */
void
lang_scan_line(const struct language *lang, struct lang_state *state,
               const char *text, size_t length, unsigned char *roles);


/* As lang_scan_line; "marks", which may be NULL, gets for each byte the bits
 * LANG_MARK_HOST and LANG_MARK_CODE. */
void
lang_scan_marks(const struct language *lang, struct lang_state *state,
                const char *text, size_t length, unsigned char *roles,
                unsigned char *marks);


/* The same for the indent and the brackets: the variables inside strings
 * stay part of the string, and those of DOS are one piece. */
void
lang_scan_structure(const struct language *lang, struct lang_state *state,
                    const char *text, size_t length, unsigned char *roles,
                    unsigned char *marks);


/* ---- The engine on a buffer ---- */

/* An opening bracket which is not closed yet: its line, its place in the
 * list of openers which that line leaves open, and its pair.  A "line" of
 * SIZE_MAX stands for none. */
struct lang_enc {
    size_t line;
    size_t index;
    size_t pair;
};

/*
 * An analysis of one buffer by one language.  It keeps, for every line it
 * has seen, the scanner state at the start of the line and the innermost
 * bracket which is open at its end.  It is valid while the buffer is not
 * changed in more than the white space at the start of lines;
 * lang_an_bind makes it fresh when the buffer, the language or the text is
 * not the same.
 */
struct lang_an {
    const struct language *lang;
    const struct buffer *buffer;
    unsigned long change;
    unsigned revision;      /* The revision of "lang" the states are for. */
    struct lang_state *states;
    struct lang_enc *enc;
    size_t count;
    size_t capacity;
    struct lang_enc *stack;
    size_t stack_count;
    size_t stack_capacity;
    unsigned char *roles;
    unsigned char *marks;   /* LANG_MARK_..., of the line of "roles". */
    size_t roles_capacity;
};


void
lang_an_init(struct lang_an *an);


void
lang_an_free(struct lang_an *an);


/* Tell the analysis that only the white space at the start of lines was
 * changed since the last call of lang_an_bind (or of this): what it kept
 * stays good. */
void
lang_an_resync(struct lang_an *an);


/* Use this language and buffer; drops what was kept if anything changed. */
void
lang_an_bind(struct lang_an *an, const struct language *lang,
             const struct buffer *buffer);


/* The roles of every byte of a line: the array stays good until the next
 * call.  Returns the length of the line; NULL in "roles" when the line does
 * not exist or memory is short. */
size_t
lang_an_roles(struct lang_an *an, size_t line, const unsigned char **roles);


/* The state at the start of a line. */
struct lang_state
lang_an_state(struct lang_an *an, size_t line);


/* ---- Indent ---- */

/* The width in columns of the white space at the start of a line. */
size_t
lang_line_indent(const struct lang_an *an, size_t line);


/*
 * The indent a line should have by the rules of the language, in columns
 * from the first column (the code column of a fixed form language is
 * included).  For "regular" it is the indent of the line above, for "none"
 * the indent which the line has.
 */
size_t
lang_calc_indent(struct lang_an *an, size_t line);


/* Whether a line is one whose indent depends on what it holds: it starts
 * with a closing bracket or word, a word which outdents or aligns. */
int
lang_line_electric(struct lang_an *an, size_t line);


/* The white space for a width: tabs as far as the tab stops allow when the
 * language uses tabs, then spaces.  Returns the length; the text is not
 * ended by NUL, and "size" is the room (the result is cut to it). */
size_t
lang_indent_text(const struct language *lang, const struct buffer *buffer,
                 size_t width, char *text, size_t size);


/* Give a line the indent (a width in columns).  Returns zero, or nonzero on
 * failure. */
int
lang_set_line_indent(struct buffer *buffer, const struct language *lang,
                     size_t line, size_t width);


/* Move the indent of lines "first" to "last" to the next tab stop of the
 * language (in) or the stop before (out).  Blank lines and the lines inside
 * a string stay.  Returns the number of lines changed. */
size_t
lang_slide(struct lang_an *an, struct buffer *buffer, size_t first,
           size_t last, int out);


/* ---- Comments ---- */

/*
 * Comment the lines out: with the line comment mark at the column of the
 * least indent of the lines, or, when the data say so (or there is no line
 * comment), as a block: the opening mark on a line of its own above the
 * lines and the closing mark on a line of its own below them, both in the
 * column where the block opens.  Returns the number of lines changed
 * (added included), zero if there is nothing to do.
 */
size_t
lang_comment_block(struct lang_an *an, struct buffer *buffer, size_t first,
                   size_t last);


/* Undo it: a block form (the two lines) or a line comment mark on each
 * line.  Returns the number of lines changed or removed. */
size_t
lang_uncomment_block(struct lang_an *an, struct buffer *buffer, size_t first,
                     size_t last);


/* ---- Templates ---- */

/*
 * Expand the abbreviation which stands before the cursor (the line holds
 * only it, after the indent), at "line" and byte "offset".  The result is
 * zero and the cursor in "cursor_line" and "cursor_column"; one if there is
 * no template for the text; negative on failure.
 */
int
lang_expand_template(struct lang_an *an, struct buffer *buffer, size_t line,
                     size_t offset, size_t *cursor_line,
                     size_t *cursor_column);


/* ---- Brackets ---- */

enum lang_match {
    LANG_MATCH_FOUND,
    LANG_MATCH_NOT_BRACKET,     /* Nothing to match at the place. */
    LANG_MATCH_NONE             /* A bracket with no partner. */
};

/*
 * Find the partner of the bracket at the line and byte offset: an opening
 * one searches forward, a closing one backward, skipping the strings and
 * comments of the language and counting only brackets of the same pair.  An
 * angle pair is matched only if the language lists it (or "angles" is not
 * zero).
 */
enum lang_match
lang_match_bracket(struct lang_an *an, size_t line, size_t offset, int angles,
                   size_t *match_line, size_t *match_offset);


enum lang_problem {
    LANG_PROBLEM_NONE,
    LANG_PROBLEM_UNMATCHED_OPEN,
    LANG_PROBLEM_UNMATCHED_CLOSE,
    LANG_PROBLEM_MISMATCH       /* A closing bracket of another pair. */
};

/*
 * Check every bracket of the buffer, with a stack: the first one which is
 * wrong is reported with its place and its character.  The result is
 * LANG_PROBLEM_NONE when all match.
 */
enum lang_problem
lang_check_brackets(struct lang_an *an, int angles, size_t *line,
                    size_t *offset, int *bracket);


/* ---- Routines ---- */

struct lang_routine {
    char name[64];
    size_t line;
};


/*
 * The state of a search for the routines which can stop and go on: the array
 * found so far (from malloc), the braces which are open and the next line.
 * Start with a zeroed one; free "list" when done.  If the text changes, the
 * caller frees the list and zeroes the job to start again.
 */
struct lang_routine_job {
    struct lang_routine *list;
    size_t found;
    size_t capacity;
    size_t depth;
    size_t line;                /* The next line to read, from zero. */
};


/* Read at most "max_lines" more lines for the routines.  Returns zero, or
 * nonzero if memory is short (the job is then empty). */
int
lang_routines_range(struct lang_an *an, struct lang_routine_job *job,
                    size_t max_lines);


/* Whether the job has read every line of the buffer. */
int
lang_routines_done(const struct lang_an *an,
                   const struct lang_routine_job *job);


/* Find the routines of the buffer.  The array is from malloc (the caller
 * frees it).  Returns zero, or nonzero if memory is short. */
int
lang_routines(struct lang_an *an, struct lang_routine **routines,
              size_t *count);

/* The byte which continues a line, or zero: the "^" of cmd is the command
 * separator under the rules of 4NT. */
int
lang_continuation(const struct language *lang);

#endif
