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
 * Unit test of the language data and the scanner: the reader of the data
 * files (good and bad data), the sets of languages and the choice of a
 * language by file name, the tab stops, the roles which the scanner gives
 * to every byte of a line with the state carried from line to line, the list
 * of routines of each language, and the primitives of macro_lang.c which
 * give these (language_for_extension, set_language, line_roles,
 * routine_list).  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "lang.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct lang_set set;


static const struct language *
find(const char *name)
{
    const struct language *lang = lang_set_find(&set, name);

    CHECK(lang != NULL);

    return lang;
}


/* ---- The reader ---- */

struct bad_case {
    const char *text;
    const char *message;    /* A part of the message. */
};


static const struct bad_case bad_cases[] = {
    { "", "no language line" },
    { "tabs 4\n", "no language line" },
    { "language\n", "language needs one name" },
    { "language a b\n", "language needs one name" },
    { "language x\nfrobnicate 1\n", "line 2: unknown directive" },
    { "language x\ntabs 0\n", "tabs must be" },
    { "language x\ntabs 33\n", "tabs must be" },
    { "language x\ntabs four\n", "expected a number" },
    { "language x\ntab-columns 4\n", "at least two" },
    { "language x\ntab-columns 4 4\n", "must rise" },
    { "language x\ntab-columns 0 4\n", "must rise" },
    { "language x\nuse-tabs maybe\n", "expected true or false" },
    { "language x\nindent-mode clever\n", "unknown indent mode" },
    { "language x\nstring \"\n", "not closed" },
    { "language x\nstring a\"b c\n", "quote inside a word" },
    { "language x\nstring \"a\"b \"c\"\n", "follows a quoted word" },
    { "language x\nstring \"\\q\" \"x\"\n", "unknown escape" },
    { "language x\nstring \"\\x\" \"x\"\n", "bad \\x escape" },
    { "language x\nstring \"\\x00\" \"x\"\n", "bad \\x escape" },
    { "language x\nstring \"a\"\n", "needs an opening and a closing" },
    { "language x\nstring \"a\" \"b\" escape\n", "unknown option" },
    { "language x\nstring \"a\" \"b\" escape \"ab\"\n", "not one byte" },
    { "language x\nstring \"a\" \"b\" fancy\n", "unknown option" },
    { "language x\ncharacter \"a\" \"b\" multiline\n", "unknown option" },
    { "language x\nstring \"a\" \"b\" max 3\n", "unknown option" },
    { "language x\nblock-comment \"/*\"\n", "unknown directive or wrong" },
    { "language x\nblock-comment a b c\n", "bad block-comment" },
    { "language x\nline-comment\n", "needs at least one word" },
    { "language x\nbracket ( ) extra\n", "bad bracket" },
    { "language x\nbracket (( )\n", "bad bracket" },
    { "language x\nblock begin\n", "unknown directive or wrong" },
    { "language x\nalign-with else\n", "needs a word and its openers" },
    { "language x\nmiddle else\n", "needs a word and its openers" },
    { "language x\nsuffix end\n", "needs a word and what may follow" },
    { "language x\ntemplate\n", "needs one name" },
    { "language x\ntemplate a\n| text\n", "has no end" },
    { "language x\ntemplate a\nbogus\nend\n", "only | lines and end" },
    { "language x\npreprocessor ##\n", "needs one byte" },
    { "language x\nfields keyword\n", "unknown directive or wrong" },
    { "language x\nfields keyword nonesuch\n", "bad role in fields" },
    { "language x\nfields nonesuch keyword\n", "bad role in fields" },
    { "language x\ncells keyword string comment\n",
      "unknown directive or wrong" },
    { "language x\ncells keyword string comment nonesuch\n",
      "bad role in cells" },
    { "language x\ncells nonesuch string comment normal\n",
      "bad role in cells" },
    { "language x\ncontinuation\n", "unknown directive or wrong" },
    { "language x\nroutine-c true\nroutine-depth 3 1\n", "below the minimum" },
    { "language x\ncomment-column 1 \"123456789\"\n", "too many comment" },
    { "language x\nkeywords \"abcdefghijklmnopqrstuvwxyz\"\n", "bad length" },
    { "language x\nregion a\n", "unknown directive or wrong" },
    { "language x\nregion a b nest\n", "unknown directive or wrong" },
    { "language x\nregion a b nest xx\n", "bad region" },
    { "language x\nregion a b depth c\n", "bad region" },
    { "language x\nregion \"\" b\n", "bad" },
    { "language x\ncharacter-code\n", "unknown directive or wrong" },
    { "language x\ncharacter-code abcdefgh\n", "needs from one to 7" },
    { "language x\nnumber-prefix \"\"\n", "needs from one to 7" },
    { "language x\nnumber-chars abcdefgh\n", "needs from one to 7" },
    { "language x\nexponent-letters abcdefgh\n", "needs from one to 7" },
    { "language x\nblock-comment a b fancy\n", "bad block-comment option" },
    { "language x\nblock-comment a b nested nested\n",
      "bad block-comment option" },
    { "language x\nblock-comment a b directive directive\n",
      "bad block-comment option" },
    { "language x\nblock-comment a b nested directive x\n",
      "unknown directive or wrong" },
    { "language x\nblock-comment a b nested directive column1\n",
      "unknown directive or wrong" },
    { "language x\nstring a b tick\n", "unknown option" },
    { "language x\ncharacter a b nested\n", "unknown option" },
    { "language x\nheredoc a close\n", "unknown option" },
    { "language x\nheredoc a close \"\"\n", "bad" },
    { "language x\nattribute-mark\n", "unknown directive or wrong" },
    { "language x\nattribute-mark abcd\n", "needs from one to 3" },
    { "language x\ncharacter-name\n", "unknown directive or wrong" },
    { "language x\ncharacter-name abcdefghijklm\n", "bad length" },
    { "language x\nsymbol-mark :\n", "unknown directive or wrong" },
    { "language x\nsymbol-mark :: string\n", "bad symbol-mark" },
    { "language x\nsymbol-mark : colour\n", "bad symbol-mark" },
    { "language x\nsymbol-mark a string\nsymbol-mark b string\n"
      "symbol-mark c string\nsymbol-mark d string\n",
      "too many symbol-mark" },
    { "language x\nunless-first-line\n", "unknown directive or wrong" },
    { "language x\nunless-first-line shebang\n",
      "unknown kind of first line" },
    { "language x\nextensions-if-first-line\n",
      "unknown directive or wrong" },
    { "language x\nextensions-if-first-line clause\n",
      "unknown directive or wrong" },
    { "language x\nextensions-if-first-line shebang pl\n",
      "unknown kind of first line" },
    { "language x\nstring \"a\" \"b\" code\n", "unknown option" },
    { "language x\nneeds-first-lines\n", "unknown directive or wrong" },
    { "language x\nneeds-first-lines include\n",
      "unknown directive or wrong" },
    { "language x\nneeds-first-lines make-rule x\n",
      "unknown kind of first lines" },
    { "language x\nunless-first-line starts\n",
      "unknown kind of first line" },
    { "language x\nunless-first-line shebang x\n",
      "unknown kind of first line" },
    { "language x\nword-numbers\n", "unknown directive or wrong" },
    { "language x\nword-numbers maybe\n", "expected true or false" }
};


static void
test_bad_data(void)
{
    size_t i;

    for (i = 0; i < sizeof bad_cases / sizeof bad_cases[0]; i++) {
        char error[200];
        struct language *lang = lang_parse(bad_cases[i].text,
                                           strlen(bad_cases[i].text), error,
                                           sizeof error);

        if (lang != NULL) {
            printf("FAILED bad case %lu was accepted\n", i);
            failures++;
            lang_free(lang);

            continue;
        }
        if (strstr(error, bad_cases[i].message) == NULL) {
            printf("FAILED bad case %lu: \"%s\" lacks \"%s\"\n",
                   i, error, bad_cases[i].message);
            failures++;
        }
    }
}


/* The data words of the detection by the first lines (item C200): the
 * words which a first line starts with, and the headers which an include
 * must name. */
static void
test_first_line_words(void)
{
    static const char text[] =
        "language x\n"
        "unless-first-line starts \"let \" \"//\"\n"
        "unless-first-line starts \"#r \"\n"
        "needs-first-lines include a.h dir/\n";
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);

    CHECK(lang != NULL);
    if (lang != NULL) {
        CHECK(lang->unless_starts.count == 3);
        CHECK(lang->include_names.count == 2);
        CHECK(lang->needs_include == 1);
        CHECK(lang->unless_make_rule == 0);
        CHECK_TEXT(lang->unless_starts.items[0], "let ");
        CHECK_TEXT(lang->unless_starts.items[2], "#r ");
        lang_free(lang);
    }
    CHECK(find("forth")->unless_starts.count == 12);
    CHECK(find("forth")->needs_include == 0);
    CHECK(find("systemc")->include_names.count == 5);
    CHECK(find("systemc")->needs_include == 1);
    CHECK(find("d")->unless_make_rule == 1);
    CHECK(find("d")->unless_starts.count == 0);
}


/* The directives of the scanner which the four languages of C40 need. */
static void
test_scanner_directives(void)
{
    /* The extensions of lazarus are not claimed by pascal as well. */
    CHECK(lang_words_has(&find("pascal")->extensions, "pas", 3, 0) == 0);
    CHECK(lang_words_has(&find("pascal")->extensions, "dpr", 3, 0) != 0);
    CHECK(lang_words_has(&find("lazarus")->extensions, "pas", 3, 0) != 0);
    CHECK(find("lazarus")->tabs == 2);
    CHECK(find("lazarus")->case_sensitive == 0);
    CHECK_TEXT(find("lazarus")->title, "Lazarus Pascal");
    CHECK(find("oberon")->tabs == 2);
    CHECK(find("oberon")->case_sensitive == 1);
    CHECK_TEXT(find("oberon")->title, "Oberon-2");
    CHECK(find("ada")->tabs == 3);
    CHECK(find("ada")->case_sensitive == 0);
    CHECK(find("rust")->tabs == 4);
    CHECK(find("rust")->region_count == 2);
    CHECK(find("ada")->region_count == 1);
    CHECK_TEXT(find("eiffel")->title, "Eiffel");
    CHECK(find("eiffel")->case_sensitive == 0);
    CHECK(find("eiffel")->tabs == 4);
    CHECK(find("eiffel")->use_tabs == 1);
    CHECK(find("eiffel")->string_count == 3);
    CHECK(find("eiffel")->strings[0].wrapped == 1);
    CHECK(find("eiffel")->strings[0].verbatim == 0);
    CHECK(find("eiffel")->strings[1].verbatim == 1);
    CHECK(find("eiffel")->strings[1].multiline == 1);
    CHECK(find("eiffel")->strings[1].raw == 1);

    const char *text =
        "language tiny\n"
        "block-comment \"{$\" \"}\" directive\n"
        "block-comment \"<<\" \">>\" nested directive\n"
        "region \"#[\" \"]\" nest [\n"
        "region pragma \";\"\n"
        "character \"'\" \"'\" tick\n"
        "character-code #^\n"
        "number-prefix $%\n"
        "number-chars #\n"
        "exponent-letters eEdD\n";
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);

    CHECK(lang != NULL);
    if (lang == NULL) {
        printf("%s\n", error);

        return;
    }
    CHECK(lang->block_comment_count == 2);
    CHECK(lang->block_comments[0].directive == 1);
    CHECK(lang->block_comments[0].nested == 0);
    CHECK(lang->block_comments[1].directive == 1);
    CHECK(lang->block_comments[1].nested == 1);
    CHECK(lang->region_count == 2);
    CHECK_TEXT(lang->regions[0].open, "#[");
    CHECK_TEXT(lang->regions[0].close, "]");
    CHECK(lang->regions[0].nest == '[');
    CHECK_TEXT(lang->regions[1].open, "pragma");
    CHECK(lang->regions[1].nest == 0);
    CHECK(lang->characters[0].tick == 1);
    CHECK_TEXT(lang->character_codes, "#^");
    CHECK_TEXT(lang->number_prefix, "$%");
    CHECK_TEXT(lang->number_chars, "#");
    CHECK_TEXT(lang->exponent_letters, "eEdD");
    lang_free(lang);
}


static void
test_good_data(void)
{
    const char *text =
        "# A small language.\n"
        "language tiny\n"
        "title \"A tiny one\"\n"
        "extensions TNY t\n"
        "filenames Tinyfile\n"
        "case-sensitive false\n"
        "tabs 5\n"
        "use-tabs true\n"
        "indent-mode smart\n"
        "line-comment \"#\" \"--\"\n"
        "block-comment \"<<\" \">>\" nested\n"
        "string \"\\\"\" \"\\\"\" escape \"\\\\\" multiline\n"
        "character \"'\" \"'\" max 4\n"
        "preprocessor @\n"
        "continuation \"\\\\\"\n"
        "keywords one two\n"
        "keywords three\n"
        "bracket ( )\n"
        "bracket { } block\n"
        "block begin end\n"
        "suffix end if\n"
        "template t\n"
        "    | first \\c\n"
        "    |> second\n"
        "end\n"
        "   \n"
        "routine-c true\n"
        "routine-depth 1 2\n";
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);

    CHECK(lang != NULL);
    if (lang == NULL) {
        printf("%s\n", error);

        return;
    }
    CHECK_TEXT(lang->name, "tiny");
    CHECK_TEXT(lang->title, "A tiny one");
    CHECK(lang->case_sensitive == 0);
    CHECK(lang->tabs == 5);
    CHECK(lang->use_tabs == 1);
    CHECK(lang->indent_mode == LANG_INDENT_SMART);
    CHECK(lang->line_comments.count == 2);
    CHECK(lang->block_comment_count == 1);
    CHECK(lang->block_comments[0].nested == 1);
    CHECK(lang->string_count == 1);
    CHECK(lang->strings[0].escape == '\\');
    CHECK(lang->strings[0].multiline == 1);
    CHECK(lang->character_count == 1);
    CHECK(lang->characters[0].max == 4);
    CHECK(lang->characters[0].tick == 0);
    CHECK(lang->preprocessor == '@');
    CHECK(lang->continuation == '\\');
    CHECK(lang->keywords.count == 3);
    CHECK(lang->pair_count == 3);
    CHECK(lang->pairs[1].block == 1);
    CHECK(lang->pairs[0].block == 0);
    CHECK(lang->pairs[2].is_word == 1);
    CHECK(lang->suffix_count == 1);
    CHECK(lang->template_count == 1);
    CHECK(lang->templates[0].count == 2);
    CHECK_TEXT(lang->templates[0].lines[0], "first \\c");
    CHECK_TEXT(lang->templates[0].lines[1], ">second");
    CHECK(lang->routine_c == 1);
    CHECK(lang->routine_min_depth == 1 && lang->routine_max_depth == 2);
    CHECK(lang->code_column == 1);
    CHECK(lang_words_has(&lang->keywords, "TWO", 3, 0) == 1);
    CHECK(lang_words_has(&lang->keywords, "TWO", 3, 1) == 0);
    CHECK(lang_words_has(&lang->keywords, "twox", 3, 0) == 1);
    CHECK(lang_words_has(&lang->keywords, "tw", 2, 0) == 0);
    CHECK(lang_words_has(&lang->keywords, "", 0, 0) == 0);
    CHECK(lang_words_has(&lang->keywords, "four", 4, 0) == 0);
    lang_free(lang);

    /* Data without a final newline and with CR LF line ends. */
    lang = lang_parse("language a\r\ntabs 2", 18, error, sizeof error);
    CHECK(lang != NULL);
    if (lang != NULL) {
        CHECK(lang->tabs == 2);
        lang_free(lang);
    }
}


/* ---- The directive fields (the language keys) ---- */

/* The roles of one line of a language of fields, as the letters of
 * LANG_ROLE_LETTERS. */
static void
field_roles(const struct language *lang, struct lang_state *state,
            const char *text, char *out)
{
    unsigned char roles[64];
    size_t length = strlen(text);
    size_t i;

    memset(roles, 0xff, sizeof roles);
    lang_scan_line(lang, state, text, length, roles);
    for (i = 0; i < length; i++) {
        out[i] = LANG_ROLE_LETTERS[roles[i]];
    }
    out[length] = '\0';
}


static void
test_fields(void)
{
    static const struct {
        const char *role;
        char letter;
    } names[] = {
        { "normal", '.' }, { "comment", 'c' }, { "string", 's' },
        { "character", 'h' }, { "keyword", 'k' }, { "number", 'n' },
        { "directive", 'p' }
    };
    char text[200];
    char out[64];
    char error[200];
    struct lang_state state;
    const struct language *keys;
    struct language *lang;
    size_t i;

    /* Every role can be named, the first for the head, the second for the
     * tail. */
    for (i = 0; i < 7; i++) {
        snprintf(text, sizeof text, "language x\nfields %s %s\n",
                 names[i].role, names[(i + 3) % 7].role);
        lang = lang_parse(text, strlen(text), error, sizeof error);
        CHECK(lang != NULL);
        if (lang == NULL) {
            continue;
        }
        memset(&state, 0, sizeof state);
        field_roles(lang, &state, "ab cd", out);
        CHECK(out[0] == names[i].letter && out[1] == names[i].letter);
        CHECK(out[2] == names[(i + 3) % 7].letter);
        CHECK(out[4] == names[(i + 3) % 7].letter);
        lang_free(lang);
    }

    /* The shipped language keys: key, command, heading, blanks and tabs. */
    keys = lang_set_find(&set, "keys");
    CHECK(keys != NULL);
    if (keys == NULL) {
        return;
    }
    memset(&state, 0, sizeof state);
    field_roles(keys, &state, "<F1> help me", out);
    CHECK_TEXT(out, "kkkkssssssss");
    field_roles(keys, &state, "  <F1>\thelp", out);
    CHECK_TEXT(out, "..kkkk.ssss");
    field_roles(keys, &state, "Key bindings: 3", out);
    CHECK_TEXT(out, "ccccccccccccccc");
    field_roles(keys, &state, "  Key a", out);
    CHECK_TEXT(out, "..ccccc");
    field_roles(keys, &state, "Keys b", out);
    CHECK_TEXT(out, "pppppp");
    field_roles(keys, &state, "<F2>", out);
    CHECK_TEXT(out, "kkkk");
    field_roles(keys, &state, "", out);
    CHECK_TEXT(out, "");

    /* Cells: the key, the command which follows it, the description, the
     * title of a group; the cells are cut at two blanks and at tabs. */
    field_roles(keys, &state, "<F1>   cmd   some text", out);
    CHECK_TEXT(out, "kkkk...sss...ccccccccc");
    field_roles(keys, &state, "<F1> cmd one  some text", out);
    CHECK_TEXT(out, "kkkkssssssss..ccccccccc");
    field_roles(keys, &state, "<F1>   a b  c", out);
    CHECK_TEXT(out, "kkkk...sss..c");
    field_roles(keys, &state, "<A>  x  <B>  y", out);
    CHECK_TEXT(out, "kkk..s..kkk..s");
    field_roles(keys, &state, "<A>  <B>  y", out);
    CHECK_TEXT(out, "kkk..kkk..s");
    field_roles(keys, &state, "Editing", out);
    CHECK_TEXT(out, "ppppppp");
    field_roles(keys, &state, "Left group  Right group", out);
    CHECK_TEXT(out, "pppppppppp..ppppppppppp");
    field_roles(keys, &state, "   ", out);
    CHECK_TEXT(out, "...");

    /* Nothing goes from one line to the next, whatever the state was. */
    memset(&state, 0, sizeof state);
    state.mode = LANG_MODE_BLOCK_COMMENT;
    state.depth = 3;
    field_roles(keys, &state, "<F1> x", out);
    CHECK_TEXT(out, "kkkkss");
    CHECK(state.mode == LANG_MODE_NORMAL);
}


/* ---- The set of languages ---- */

static const char *const all_names[] = {
    "ada", "algol68", "basic", "batch", "c", "cb", "cobol", "csharp", "d",
    "dart", "eiffel", "forth", "fortran", "go",
    "html",
    "java",
    "javascript", "json", "keys", "lazarus", "lisp", "modula2", "oberon",
    "pascal", "perl", "php", "pl1", "powershell", "prolog", "python", "r",
    "rust", "shell", "swift", "systemc",
    "text", "verilog", "vhdl", "xml", "zig"
};


struct file_case {
    const char *file;
    const char *language;   /* NULL if none. */
};


static const struct file_case file_cases[] = {
    { "a.c", "c" }, { "dir/sub.d/a.h", "c" }, { "a.CPP", "c" },
    { "x.py", "python" }, { "x.sh", "shell" }, { ".bashrc", "shell" },
    { "/home/me/.bashrc", "shell" }, { "x.rs", "rust" }, { "x.go", "go" },
    { "X.java", "java" }, { "x.js", "javascript" }, { "x.json", "json" },
    { "x.xml", "xml" }, { "x.html", "html" }, { "x.pas", "lazarus" },
    { "x.lpr", "lazarus" }, { "x.LPK", "lazarus" }, { "x.pp", "lazarus" },
    { "x.inc", "lazarus" }, { "x.p", "pascal" }, { "x.dpr", "pascal" },
    { "x.ob2", "oberon" }, { "x.Obn", "oberon" }, { "x.ob", "oberon" },
    { "x.lfm", NULL }, { "x.lrs", NULL }, { "x.ads", "ada" },
    { "x.ada", "ada" },
    { "x.MOD", "modula2" }, { "x.adb", "ada" }, { "x.bas", "basic" },
    { "x.cob", "cobol" }, { "x.f", "fortran" }, { "x.txt", "text" },
    { "x.e", "eiffel" }, { "dir/X.E", "eiffel" },
    { "x.r", "r" }, { "dir/X.R", "r" }, { ".Rprofile", "r" },
    { "x.v", "verilog" }, { "x.SV", "verilog" }, { "x.vh", "verilog" },
    { "x.svh", "verilog" },
    { "x.vhd", "vhdl" }, { "x.VHDL", "vhdl" },
    { "x.php", "php" }, { "x.pl", "perl" }, { "x.PM", "perl" },
    { "x.ps1", "powershell" }, { "x.PSM1", "powershell" },
    { "x.psd1", "powershell" },
    { "x.bat", "batch" }, { "X.CMD", "batch" }, { "x.btm", "batch" },
    { "README", "text" }, { "a.unknown", NULL }, { "noext", NULL },
    { "trailingdot.", NULL }, { "", NULL }, { "dir.c/file", NULL },
    { "x.zig", "zig" }, { "build.zig.zon", "zig" },
    { "x.cs", "csharp" }, { "dir/X.CS", "csharp" }, { "x.csx", "csharp" },
    { "x.swift", "swift" }, { "dir/X.SWIFT", "swift" },
    { "x.dart", "dart" }, { "dir/X.Dart", "dart" },
    { "x.d", "d" }, { "dir/X.D", "d" }, { "x.di", "d" }, { "a.d.in", NULL },
    { "x.pro", "prolog" }, { "dir/X.PRO", "prolog" }, { "x.P", "pascal" },
    { "x.lisp", "lisp" }, { "dir/X.LISP", "lisp" }, { "x.lsp", "lisp" },
    { "x.cl", "lisp" }, { "x.asd", "lisp" }, { ".sbclrc", "lisp" },
    { "x.el", NULL },
    { "x.pl1", "pl1" }, { "dir/X.PLI", "pl1" }, { "x.plx", "pl1" },
    { "x.d", "d" }, { "dir/X.D", "d" }, { "x.di", "d" }, { "a.d.in", NULL },
    { "x.cc", "c" }, { "x.hpp", "c" },
    { "x.a68", "algol68" }, { "dir/X.A68", "algol68" }, { "x.alg", "algol68" },
    { "dir/X.Alg", "algol68" }, { "x.a68.in", NULL },
    { "x.fs", "forth" }, { "dir/X.FTH", "forth" }, { "x.4th", "forth" },
    { "x.forth", "forth" }
};


static void
test_set(void)
{
    size_t i;

    CHECK(set.count == sizeof all_names / sizeof all_names[0]);
    CHECK_TEXT(set.errors, "");
    for (i = 0; i < sizeof all_names / sizeof all_names[0]; i++) {
        const struct language *lang = lang_set_find(&set, all_names[i]);

        CHECK(lang != NULL);
        if (lang != NULL) {
            CHECK_TEXT(lang->name, all_names[i]);
        }
    }
    CHECK(lang_set_find(&set, "nonesuch") == NULL);
    for (i = 0; i < sizeof file_cases / sizeof file_cases[0]; i++) {
        const struct language *lang = lang_set_for_file(&set,
                                                        file_cases[i].file);

        if (file_cases[i].language == NULL) {
            if (lang != NULL) {
                printf("FAILED file case %lu: %s is %s\n",
                       i, file_cases[i].file, lang->name);
                failures++;
            }
        } else if (lang == NULL ||
                   strcmp(lang->name, file_cases[i].language) != 0) {
            printf("FAILED file case %lu: %s\n", i,
                   file_cases[i].file);
            failures++;
        }
    }
}


static void
test_set_scan(void)
{
    char root[300];
    char path[400];
    struct lang_set other;
    FILE *stream;
    const char *tmp = getenv("TMPDIR");

    snprintf(root, sizeof root, "%s/lang-test-XXXXXX",
             tmp != NULL ? tmp : "/tmp");
    CHECK(mkdtemp(root) != NULL);
    snprintf(path, sizeof path, "%s/lang", root);
    CHECK(mkdir(path, 0755) == 0);
    snprintf(path, sizeof path, "%s/lang/zed.lang", root);
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("language zed\nextensions zed\ntabs 2\n", stream);
        fclose(stream);
    }
    snprintf(path, sizeof path, "%s/lang/bad.lang", root);
    stream = fopen(path, "w");
    if (stream != NULL) {
        fputs("language bad\nfrobnicate\n", stream);
        fclose(stream);
    }
    snprintf(path, sizeof path, "%s/lang/wrong.lang", root);
    stream = fopen(path, "w");
    if (stream != NULL) {
        fputs("language other\n", stream);
        fclose(stream);
    }
    snprintf(path, sizeof path, "%s/lang/c.lang", root);
    stream = fopen(path, "w");
    if (stream != NULL) {
        fputs("language c\nextensions qq\ntabs 7\n", stream);
        fclose(stream);
    }
    snprintf(path, sizeof path, "%s/lang/note.txt", root);
    stream = fopen(path, "w");
    if (stream != NULL) {
        fputs("not a language\n", stream);
        fclose(stream);
    }
    lang_set_init(&other);
    snprintf(path, sizeof path, "%s/lang", root);
    lang_set_scan(&other, path);
    snprintf(path, sizeof path, "%s/macros/lang", LMSB_MACROS_SOURCE);
    snprintf(path, sizeof path, "%s/lang", LMSB_MACROS_SOURCE);
    lang_set_scan(&other, path);

    /* The first directory wins for a name, so c has 7 columns here. */
    CHECK(lang_set_find(&other, "zed") != NULL);
    CHECK(lang_set_find(&other, "bad") == NULL);
    CHECK(lang_set_find(&other, "other") == NULL);
    CHECK(strstr(other.errors, "bad.lang: line 2") != NULL);
    CHECK(strstr(other.errors, "wrong.lang: the language name") != NULL);
    CHECK(lang_set_find(&other, "c") != NULL &&
          lang_set_find(&other, "c")->tabs == 7);
    CHECK(lang_set_for_file(&other, "a.qq") == lang_set_find(&other, "c"));
    CHECK(lang_set_for_file(&other, "a.c") == NULL ||
          lang_set_for_file(&other, "a.c") != lang_set_find(&other, "c"));
    CHECK(lang_set_find(&other, "python") != NULL);
    lang_set_free(&other);

    /* A directory which does not exist gives nothing. */
    lang_set_init(&other);
    lang_set_scan(&other, "/nonexistent/lang");
    CHECK(other.count == 0);
    lang_set_free(&other);

    snprintf(path, sizeof path, "%s/lang/zed.lang", root);
    unlink(path);
    snprintf(path, sizeof path, "%s/lang/bad.lang", root);
    unlink(path);
    snprintf(path, sizeof path, "%s/lang/wrong.lang", root);
    unlink(path);
    snprintf(path, sizeof path, "%s/lang/c.lang", root);
    unlink(path);
    snprintf(path, sizeof path, "%s/lang/note.txt", root);
    unlink(path);
    snprintf(path, sizeof path, "%s/lang", root);
    rmdir(path);
    rmdir(root);
}


/* ---- Tabs ---- */

static void
test_tabs(void)
{
    const struct language *c = find("c");
    const struct language *cobol = find("cobol");
    const struct language *text = find("text");
    struct buffer *buffer = buffer_new();
    size_t column;

    /* C: columns 1, 4, 7 are the stops 0, 3, 6, and so on. */
    CHECK(lang_next_tab_stop(c, 0) == 3);
    CHECK(lang_next_tab_stop(c, 2) == 3);
    CHECK(lang_next_tab_stop(c, 3) == 6);
    CHECK(lang_next_tab_stop(c, 4) == 6);
    CHECK(lang_next_tab_stop(c, 100) == 102);
    CHECK(lang_next_tab_stop(text, 0) == 8);
    CHECK(lang_next_tab_stop(text, 8) == 16);
    /* COBOL: columns 8, 12, 16 from one are 7, 11, 15 from zero. */
    CHECK(lang_next_tab_stop(cobol, 0) == 7);
    CHECK(lang_next_tab_stop(cobol, 7) == 11);
    CHECK(lang_next_tab_stop(cobol, 10) == 11);
    CHECK(lang_next_tab_stop(cobol, 71) == 75);
    CHECK(lang_next_tab_stop(cobol, 80) == 83);
    CHECK(buffer != NULL);
    if (buffer == NULL) {
        return;
    }
    lang_apply_tabs(c, buffer);
    for (column = 0; column < 40; column++) {
        CHECK(buffer_next_tab_stop(buffer, column) ==
              lang_next_tab_stop(c, column));
    }
    lang_apply_tabs(cobol, buffer);
    for (column = 0; column < 120; column++) {
        CHECK(buffer_next_tab_stop(buffer, column) ==
              lang_next_tab_stop(cobol, column));
    }
    lang_apply_tabs(text, buffer);
    for (column = 0; column < 40; column++) {
        CHECK(buffer_next_tab_stop(buffer, column) ==
              lang_next_tab_stop(text, column));
    }
    buffer_free(buffer);
}


/* ---- The scanner ---- */

/*
 * A case is a language and the line (or lines) cut in pieces which are
 * separated by "~": the first byte of a piece is the letter of the role of
 * the rest of the piece (. plain, c comment, s string, h character, k
 * keyword, n number, p directive), and the piece "\n" breaks the line.
 */
struct scan_case {
    const char *language;
    const char *pieces;
};


static const struct scan_case scan_cases[] = {
    { "c", "kint~. x = ~n0x1F~.; ~c// c" },
    { "c", ".x = ~s\"a\\\"b\"~.; y" },
    { "c", ".ifx ~kif~.(x)" },
    { "c", "h'a'~. ~h'\\n'~. ~h'\\''~. z" },
    { "c", ".a ~c/* b */~. c" },
    { "c", "c/* a~\n~cb */~. c~\n~.d" },
    { "c", "c/* a /* b */~. c */" },
    { "c", ".x = ~n1.5e+3~. + ~n.5~. + ~n12ul~.;" },
    { "c", "p#include <a.h> ~c// x" },
    { "c", "p#define A \\~\n~p  b c~\n~.d" },
    { "c", "p#define A ~c/* c */~p 1" },
    { "c", "c// a \\~\n~cb~\n~.c" },
    { "c", ".s = ~s\"abc\\~\n~sdef\"~.;~\n~.x" },
    { "c", ".a = ~s\"unterminated~\n~.b" },
    { "c", "p  # x" },
    { "c", "kint~. a = '" },
    { "c", "ksizeof~.(~kint~.)" },
    { "c", ".x #y ~kif" },
    { "python", ".x = ~s\'\'\'a~\n~sb\'\'\'~. + ~s\"c\"~. ~c# d" },
    { "python", "kdef~. f(x): ~kreturn~. ~kNone" },
    { "python", ".x = ~s'a#b'~. ~c# c" },
    { "python", ".x = ~s\"\"\"~sa\\\"\"\"~s\"\"\"~. y" },
    { "shell", "kecho~. ~s'a\\b'~. ~s\"c\\\"d\"~. ~c# e" },
    { "shell", ".x=~s'a~\n~sb'" },
    { "rust", "klet~. c = ~h'a'~.; ~klet~. r: &'a str;" },
    { "rust", "c/* a /* b */ c */~. x" },
    { "rust", "klet~. s = ~sr\"a\\\"~.; x" },
    { "rust", "klet~. s = ~sr#\"a\"b\"#~.;" },
    { "rust", "klet~. a = ~h'\\u{1F600}'~.;" },
    { "go", ".x := ~s`a~\n~sb`~. + ~n1" },
    { "lazarus", "kbegin~. ~c// c" },
    { "lazarus", ".x := ~s'it''s'~.;" },
    { "lazarus", "c{ a }~. ~c(* b *)~. x" },
    { "lazarus", "p{$mode objfpc}~. ~p(*$H+*)~. x" },
    { "lazarus", "c{ (* }~. x" },
    { "lazarus", "c(* { *)~. x" },
    { "lazarus", "c(* a (* b *)~. x *)" },
    { "lazarus", "c{ a~\n~c b }~. x~\n~kend" },
    { "lazarus", "p{$IFDEF A~\n~p B}~. x" },
    { "lazarus", "c(* a~\n~c *)~. x" },
    { "lazarus", "s'a'~h#13~s'b'~h#$0D#10~.;" },
    { "lazarus", "s'a'~h^A~.;" },
    { "lazarus", ".s = ~h#65^B~.;" },
    { "lazarus", ".p^.x := a^;" },
    { "lazarus", ".x: ^~kInteger" },
    { "lazarus",
      ".x := ~n$FF~. + ~n%101~. + ~n&17~. + ~n1.5e-3~. + ~n1_000~.;" },
    { "lazarus", "n1~...~n5" },
    { "lazarus", ".x := &~ktype" },
    { "lazarus", ".a$b ~n$1F~. x%y" },
    { "lazarus", "kPROPERTY~. ~kPublished~. ~koverride~. ~kVIRTUAL" },
    { "lazarus", "c// { $x" },
    { "lazarus", ".x = ~s'abc~\n~kend" },
    { "lazarus", ".x = ~s'{$x}'~.;" },
    { "lazarus", "kasm~. mov ax, ~n1~\n~kend" },
    { "lazarus", "kclass~. (TObject) ~kprivate~. ~kprocedure~. P;" },
    { "lazarus", "c{ a }~. ~c{ b }" },
    { "lazarus", "p{$R *.res}" },
    { "lazarus", "h#1~. #x" },
    { "lazarus", "s'a'~.^~n1" },
    { "oberon", "kMODULE~. M;~\n~kIMPORT~. Out;" },
    { "oberon", "kEND~. end" },
    { "oberon", "c(* a (* b *) c *)~. x" },
    { "oberon", "c(* a (*~\n~c b *)~\n~cc *)~. x" },
    { "oberon", ".s := ~s\"a'b\"~. + ~s'c\"d'~.;" },
    { "oberon", ".s := ~s\"abc~\n~kEND" },
    { "oberon",
      ".x := ~n0FFH~. + ~n0DX~. + ~n1.5E+3~. + ~n2.0D-3~. + ~n12~.;" },
    { "oberon", ".x := ~n10~.-~n1" },
    { "oberon", "n0FFH~.+~n1" },
    { "oberon", "kPROCEDURE~. (r: T) Name;" },
    { "oberon", "kINC~.(i); ~kHALT~.(~n1~.)" },
    { "oberon", ".a ~kDIV~. b ~kMOD~. c ~kOR~. d ~kIN~. e ~kIS~. T" },
    { "oberon", "kPOINTER~. ~kTO~. ~kRECORD" },
    { "oberon", ".# x $y" },
    { "oberon", ".x := ~s\"(*\"~.;" },
    { "oberon", "kNIL~. ~kTRUE~. ~kFALSE~. nil" },
    { "oberon", "c(* ELSIF" },
    { "oberon", ".x := ~n1~.;~c(* c *)" },
    { "ada", ".x := ~s\"a\"\"b\"~.;" },
    { "ada", ".X'Length + Y'Image(I)" },
    { "ada", ".X'~kRange" },
    { "ada", "kif~. C = ~h'a'~. ~kthen" },
    { "ada", ".F(~n1~.)'Length" },
    { "ada", ".Put(~h'('~.);" },
    { "ada", ".Character'(~h'x'~.)" },
    { "ada", ".C := ~h'\"'~.;" },
    { "ada", ".C := ~h'''~.;" },
    { "ada",
      ".X := ~n16#FF#~. + ~n2#1010_1010#~. + ~n1_000~. + ~n16#F.8#E+2~.;" },
    { "ada", ".X := ~n1.5E-3~. + ~n16#A.F#~.;" },
    { "ada", "n1~...~n10" },
    { "ada", "ppragma Pack (R);~. ~c-- x" },
    { "ada", "ppragma Foo~\n~p  (A);~. X" },
    { "ada", "ppragma Foo (\"a;b\");~. x" },
    { "ada", "pPRAGMA X;" },
    { "ada", "c-- pragma X;" },
    { "ada", ".mypragma X;" },
    { "ada", ".pragma_x := ~n1~.;" },
    { "ada", "kparallel~. ~ksome~. ~kProcedure" },
    { "ada", ".S := ~s\"it's\"~.;" },
    { "ada", ".X := ~n1~.+~n2" },
    { "ada", "kfor~. I ~kin~. ~n1~...~n3~. ~kloop" },
    { "rust", "c/// doc~\n~kfn~. f() {}" },
    { "rust", "c//! inner" },
    { "rust", "c/* a /* b~\n~c c */ d~\n~cx */~. y" },
    { "rust", ".s = ~s\"a\\\"b\"~.;" },
    { "rust", ".s = ~s\"abc~\n~sdef\"~.;" },
    { "rust", ".s = ~sr##\"a\"#b\"##~.; x" },
    { "rust", ".s = ~sr#\"a~\n~s\"b~\n~s\"#~.;" },
    { "rust", "sr##\"a\"#~\n~sb\"##~.;" },
    { "rust", ".b = ~sb\"ab\\n\"~.;" },
    { "rust", ".b = ~sbr#\"x\"y\"#~.;" },
    { "rust", ".xr~s\"a\"" },
    { "rust", "kfn~. f<'a>(x: &'a T) -> &'~kstatic~. T" },
    { "rust",
      ".c = ~h'x'~.; d = ~hb'y'~.; e = ~h'\\n'~.; f = ~h'\\u{1F600}'~.; g = ~"
      "h'\\''~.;" },
    { "rust", ".<'a, 'b>(x: &'a ~kmut~. T)" },
    { "rust", ".'outer: ~kloop" },
    { "rust", "p#[derive(Debug)]~. ~kstruct~. S;" },
    { "rust", "p#![allow(dead_code)]" },
    { "rust", "p#[cfg(any(a, b))]~." },
    { "rust", "p#[doc = \"]\"]~. x" },
    { "rust", "p#[derive(~\n~p  Debug,~\n~p)]~. ~kstruct" },
    { "rust", "p#[a = [1, 2]]~." },
    { "rust", "p#[test]~. ~c// x" },
    { "rust", ".#x" },
    { "rust",
      ".x = ~n1_000i64~. + ~n0xFF_u8~. + ~n0o17~. + ~n0b1010~. + ~n1.5f32~. +"
      " ~n1e-3~. + ~n2usize~.;" },
    { "rust", "n0xE~.+~n1" },
    { "rust", "n1~..max(~n2~.)" },
    { "rust", "n1~...~n2" },
    { "rust",
      "kpub~. ~kasync~. ~kfn~. f() { ~kSelf~. ~kself~. ~kyield~. } Self_x" },
    { "rust", ".println!(~s\"x\"~.)" },
    { "rust", "kmatch~. x { _ => ~ktrue~.,}" },
    { "rust", ".x = ~n0x1p-3~.;" },
    { "rust", "p#[doc = \"a\\\"]b\"]~. x" },
    { "ada", ".F(~n1~.)'a'" },
    { "ada", ".X'a'" },
    { "ada", ".X := ~n16#F#~..A" },
    { "c", ".x = ~n1p-3~.;" },
    { "lazarus", ".#$G" },
    { "lazarus", "krecord~. ~kobject~. ~kunit~. ~kuses~. ~kinterface~. "
      "~kimplementation~. ~kproperty" },
    { "oberon", "kASSERT~.(~n1~.); ~kLONGREAL~. ~kENTIER~. ~kSHORT~. x" },
    { "pascal", "kBEGIN~. ~kbegin~. ~kBegin~. x1" },
    { "pascal", ".x := ~s'it''s'~.; ~c{ c }~. ~c(* d *)~. ~c// e" },
    { "ada", ".x := ~h'a'~.; y := X'Length; ~c-- c" },
    { "ada", "kif~. a ~kthen~. ~c-- c" },
    { "basic", "kPRINT~. ~s\"a\"~. ~c' c" },
    { "basic", ".XREM c" },
    { "basic", "cREM c~\n~kPRINT~. REMX" },
    { "json", ".{~s\"a\"~.: [~n1~., ~ktrue~., ~knull~.]}" },
    { "xml", ".<a b=~s\"c\"~.> ~c<!-- d -->~. </a>" },
    { "xml", "c<!-- a~\n~c b -->~. x" },
    { "xml", "c<![CDATA[ <b> ]]>~. x" },
    { "text", ".if (x) { \"a\" }" },
    { "javascript", ".a = ~s`x${y}~\n~sz`~.; $v" },
    { "cobol", ".000100 ~kMOVE~. X ~kTO~. Y." },
    { "cobol", "c000100* A COMMENT" },
    { "cobol", "c      * comment" },
    { "cobol", ".           ~kMOVE~. A-B ~kTO~. C. ~c*> x" },
    { "cobol", ".000100 ~kMOVE~. X ~kTO~. Y" },
    { "fortran", ".     1 ~kCALL~. S ~c! x" },
    { "fortran", "cC a comment~\n~.      ~kEND" },
    { "fortran", ".      X = ~n1~. " },
    { "dart", ".s = ~sr'''a\\~\n~sb'''~. x" },
    { "dart", "klate~. ~kfinal~. a = ~s\"~.${b}~s\"~.;" },
    { "swift", "kguard~. let_ ~kelse~. { ~kreturn~. ~knil~. }" },
    { "swift", "k@escaping~. () -> ~kSelf" },
    { "csharp", ".s = ~s@\"a~\n~sb\"\"~\n~s\"\"c\"~. + ~n1" },
    { "csharp", ".s = ~s$$\"\"\"{x}\"\"\"~. ~c/* c */" },
    { "csharp", ".s = ~s\"\"\"\"a\"\"\"b\"\"\"\"~.; x" },
    { "csharp", "p#if DEBUG ~c// x" },
    { "zig", "kconst~. a = ~s\"x\"~.; ~c//! c" },
    { "zig", "s\\\\a \" b~\n~.x" },
    { "d", "kmodule~. a.b;~\n~c/// doc~\n~c/** doc~\n~c * more */~. ~kint~. "
      "x;" },
    { "d", "c/+ a /+ b +/ c~\n~c d +/~. ~kint~. x; ~c/* e /+ */~. ~kint" },
    { "d", "c/+ /* +/~. ~kint~. a; ~c/* /+ */~. ~kint~. b;" },
    { "d", ".a = ~s\"b~\n~sc\\\"d\"~. ~kint" },
    { "d", ".a = ~sr\"b\\\"~.; ~s`c\\`~.; ~sx\"1F 2e\"~.;" },
    { "d", ".a = ~s`one~\n~stwo`~. ~kint" },
    { "d", ".a = ~sq\"(b (c) \\)\"~. ~kint" },
    { "d", ".a = ~sq\"(b (c~\n~sd) e)\"~. ~kint" },
    { "d", ".a = ~sq\"[b [c] ]\"~.; ~sq\"<d <e> >\"~.; ~sq\"{f {g}}\"~." },
    { "d", ".a = ~sq\"/b/\"~.; ~sq\"|c d|\"~.; ~sq\"'e'\"~.;" },
    { "d", ".a = ~sq\"END~\n~sb \"x\" END~\n~sEND\"~.; ~kint~. b;" },
    { "d", ".a = ~sq\"END~\n~sEND2~\n~sEND\"~.[~n0~.] ~kint" },
    { "d", ".a = q~s\"ENDx\"~. ~kint" },
    { "d", ".a = ~sq{b {c~\n~sd} e}~. ~kint" },
    { "d", ".a = ~sq{b}~. ~c// {" },
    { "d", ".a = ~h'a'~.; ~h'\\n'~.; ~h'\\u1234'~.; ~h'\\''~.; ~h'\"'" },
    { "d", ".a = ~n1_000~. + ~n0xFF_u~. + ~n0b101~. + ~n1.5e-3f~. + ~n3L~." },
    { "d", ".a = ~n0x1.8p3~. + ~n1e+3~. + ~n2i~.; ~kint~. b = "
      "a[~n1~...~n2~.];" },
    { "d", ".a = ~n10~..to!~kint" },
    { "d", "p@safe~. ~p@nogc~. ~p@property~. ~kint~. a; ~p@myAttr~.(~n1~.)" },
    { "d", ".a @ b; a~p@b" },
    { "d", "p#line 1 ~s\"x.d\"" },
    { "d", "p#!/usr/bin/rdmd" },
    { "d", ".a.length + a.init + a.is + ~kis~. + ~kin" },
    { "d", "kforeach_reverse~. (~kauto~. x; ~kscope~. ~k__traits~.) "
      "~kunittest" },
    { "d", "kbool~. ~kubyte~. ~kcreal~. ~kdchar~. ~kvoid~. ~knull~. ~kcent" },
    { "d", "k__FILE__~. ~k__gshared~. ~k__MODULE__~. ~kdeprecated~. ~ksuper" },
    { "prolog", "c% a comment~\n~.x :- y. ~c% another" },
    { "prolog", "c#!/usr/bin/swipl~\n~p:- initialization(main)." },
    { "prolog", "c/* a~\n~c  b /* c */~. x." },
    { "prolog", ".p :- X = ~s'a\\'b'~., Y = ~s\"c\"\"d\"~., Z = ~s`e`~." },
    { "prolog", ".a(~s'it''s'~., ~s'%'~.) ~c% c" },
    { "prolog", ".a(~s'b \\~\n~sc'~., ~s\"d~\n~.e" },
    { "prolog", ".a(~h0'a~., ~h0'\\n~., ~h0'''~., ~h0' ~., ~h0'\\x41\\~.)" },
    { "prolog", ".a(X0~s'a b)" },
    { "prolog", ".X = ~n16'FF~. + ~n1.5e3~. + ~n0x1F~. + ~n1_000~. + ~n0b101~."
      "." },
    { "prolog", ".X = ~n0.5~., Y = ~n1.0Inf~." },
    { "prolog", "p:- dynamic a/1, b/2." },
    { "prolog", "p:- use_module(library(lists)). ~c% x" },
    { "prolog", ".a :- b, ~kwrite~.(X), ~knl~.; ~kis~. ~kmod~. Is \\+" },
    { "prolog", ".p(X, _Y, [H|T]) --> { ~kfindall~.(X) }." },
    { "prolog", ".foo(~s\"x\"~.) :- ~kassertz~.(counter(~n1~.))." },
    { "lisp", ".(~kdefun~. f (x) ~c; more" },
    { "lisp", "c#| a #| b |# c~\n~cd |#~. (~kif~. x)" },
    { "lisp", "c#| ; |#~. (~kif~. x) ~c; #| " },
    { "lisp", ".(~kformat~. ~kt~. ~s\"a\\\"b\"~. ~s\"c~\n~sd\"~. x)" },
    { "lisp", ".(~kcar~. ~s|a b|~. ~s|c~\n~sd|~. ~s|\\||~. x)" },
    { "lisp", ".(~h#\\a~. ~h#\\Space~. ~h#\\(~. ~h#\\;~. ~h#\\\"~.)" },
    { "lisp", ".(~kcar~. ~h#\\U+00E9~. ~h#\\ ~.x ~h#\\|~. x)" },
    { "lisp", ".(~kgetf~. x ~p:key~. ~p:with-hyphen~. ~p:a1~.) ~kt~. ~knil" },
    { "lisp", ".(~kmember~. x '(a b) ~h'sym~. #~h'car~.)" },
    { "lisp", ".(foo:bar x ~p:baz~.) a'b" },
    { "lisp", ".(~kdefun~. f (~k&optional~. a ~k&key~. b ~k&rest~. c)" },
    { "lisp", ".(a-b *standard-output* ~kwith-open-file~. s)" },
    { "lisp", ".(+ ~n1~. ~n-2~. ~n+3~. ~n1.5d0~. ~n1/2~. ~n.5~. a-1 b)" },
    { "lisp", ".(~kLET~. ((x ~n1~.)) (~kLet*~. () ~kDEFUN~.))" },
    { "lisp", ".(~kdefmacro~. m (~k&body~. b) `(~kprogn~. ,@b))" },
    { "lisp", ".(a ~h\\ ~.b ~h\\)~.)" },
    { "pl1", "c/* a /* b */~. ~kEND~. x ~c/* c~\n~c d */~. ~kdo" },
    { "pl1", ".s = ~s'it''s'~.; t = ~s'101'~.B; u = ~s''~.B; ~kif" },
    { "pl1", ".s = ~s'abc~\n~kEND" },
    { "pl1", "kDeclare~. x ~kFIXED~. ~kbinary~.(~n31~.) ~kInit~.(~n1.5E-3~.)" },
    { "pl1", ".n = ~n101B~. + ~n2I~. + ~n.5~. + ~n1E5~. + ~n10" },
    { "pl1", ".a.end + p->do + x.if + ~kend~. + a.b->c.proc" },
    { "pl1", "p%INCLUDE X; ~c/* c */~p 1" },
    { "pl1", ".P ~kProc~. ~kPROCEDURE~. ~kbegin~. ~kselect~. ~kwhen~. "
      "~kotherwise~. ~kgoto~. ~kon~. ~ksignal~. ~kcondition" },
    { "pl1", "kptr~. ~kpointer~. ~kbased~. ~kstatic~. ~kautomatic~. "
      "~kcontrolled~. ~kinitial~. ~kentry~. ~kchar~. ~kcharacter~. ~kbit" },
    { "systemc", "kSC_MODULE~.(a) { ~ksc_in~.<~kbool~.> clk; ~kSC_CTOR~.(a) "
      "{ ~kSC_METHOD~.(f); ~ksensitive~. << clk; } };" },
    { "systemc", "ksc_signal~.<~ksc_uint~.<~n8~.> > s; ~ksc_time~. t(~n1.5~., "
      "~kSC_NS~.);" },
    { "systemc", "ksc_main~.(~kint~. n) { ~ksc_start~.(); ~kwait~.(); "
      "~ksc_stop~.(); }" },
    { "systemc", ".ev.notify(); p->wait; ~ksc_core~.::~ksc_time~. "
      "~knext_trigger" },
    { "systemc", ".s = ~sR\"(a \"b\" \\~\n~sc)\"~.; ~kint" },
    { "systemc", ".s = ~su8R\"(x)\"~.; ~sLR\"(y)\"~.; ~s\"z\\\"\"~." },
    { "systemc", "p#include <systemc>~\n~kusing~. ~knamespace~. ~ksc_core~.; "
      "~c// x" },
    { "systemc", "kconstexpr~. ~knullptr~. ~kstatic_cast~.<~kint~.>(x) "
      "~kvirtual~. ~koverride" },
    { "systemc", ".x = ~n0x1F~. + ~n1.5e-3f~. + ~n12ul~.; ~h'a'~.; ~h'\\n'" },
    { "algol68", "kBEGIN~. x := ~n42~. ~kEND" },
    { "algol68", "cCO~\n~cPROC a~\n~cCO~. ~kfi" },
    { "algol68", ".x := ~n1~. ~c# a #~. + ~n2~.; ~c|| b ||~. y" },
    { "algol68", "c# a~\n~cb #~. ~kfi" },
    { "algol68", ".a ~cCO x CO~. b ~cco y co~. c ~cCOMMENT z COMMENT~. d" },
    { "algol68", "ccomment a~\n~cb comment~. ~kod" },
    { "algol68", ".count co_x cop commentx begin_x beginx ~kbegin" },
    { "algol68", ".s := ~s\"a\"\"b\"~. + ~s\"c\"~.; ~kend" },
    { "algol68", ".s := ~s\"open~\n~.x" },
    { "algol68", "pPR read \"x\" PR~. ~kfi" },
    { "algol68", "kbegin~. ~kif~. x ~kthen~. y ~kfi~. ~kend~. Begin If" },
    { "algol68", ".n := ~n16r1F~. + ~n1.5e-3~. + ~n2r101~. + ~n.5~. + ~n10" },
    { "algol68", ".a := b =: c ::= d /= e =/= f" },
    { "algol68", "c#!/usr/bin/env a68g~\n~kod" },
    { "algol68", "kPROC~. f = (~kINT~. x) ~kREAL~.: x ~kOF~. y" },
    { "forth", "k:~. square ~c( n -- n*n )~. ~kdup~. ~k*~. ~k;" },
    { "forth", "kDup~. ~kSWAP~. ~k?DO~. ~kLoop~. ~k2dup~. ~k>r~. ~k1+~. ~k0=" },
    { "forth", ".foo ~c\\ a comment (x~\n~kdrop~. ~c\\" },
    { "forth", ".\\x ~kdup~. a\\ b ~c\\ c" },
    { "forth", ".(x) a(b ~c( a )~. ~kdup~. ~c( )~. ~kdrop" },
    { "forth", "c( a~\n~cb ~\n~c)~. ~kdup~. ~c( x )~. ~kdrop" },
    { "forth", ".x ~ss\" a b\"~. ~kdup~. ~s.\" c\"~. ~kdup" },
    { "forth", ".x ~sS\" a \"~. ~sc\" b\"~. ~sC\" b\"~. ~sabort\" c\"~. "
      "~sz\" c\"" },
    { "forth", ".s\"x ~kdup~. a.\" b ~s.( text)~. ~kdup~. ~s.( a~\n~.b)" },
    { "forth", ".x ~ss\\\" a\\\"b\"~. ~kdup~. ~s.( a)~.b" },
    { "forth", ".x ~ss\" unclosed~\n~kdup" },
    { "forth", "n42~. ~n-5~. ~n+7~. ~n$FF~. ~n#10~. ~n%101~. ~n0x1F~. ~n&12" },
    { "forth", "n1.~. ~n3.14e0~. ~n1e~. ~n$-ff~. ~n-$ff~. ~n.5~. ~n1.5E-3" },
    { "forth", "k1+~. ~k2dup~. ~k0=~. ~k1-~. ~k-~. ~k+~. e5 .. 0x $ -$ %2 $g" },
    { "forth", ".12abc 1.2.3 %102 #1f 0xg 1e5x ~k-" },
    { "forth", "h'a'~. ~h'\xc3\xa9'~. ~k'~. foo 'ab' 'a '' ~h'''" },
    { "forth", "k[char]~. ~h'A'~. ~k[if]~. ~k[then]~. ~k:noname~. ~kdoes>" },
    { "forth", ".x ~kdup~. foo\\bar ~c\\" }
};


static const char *
role_letters(const struct language *lang, struct lang_state *state,
             const char *text, char *out)
{
    size_t length = strlen(text);
    unsigned char roles[400];
    size_t i;

    memset(roles, 0xff, sizeof roles);
    lang_scan_line(lang, state, text, length, roles);
    for (i = 0; i < length; i++) {
        if (roles[i] == 0xff) {
            out[i] = '?';
        } else {
            out[i] = LANG_ROLE_LETTERS[roles[i]];
        }
    }
    out[length] = '\0';

    return out;
}


/* Split a case into the text and the letters of its lines. */
static void
split_case(const char *pieces, char *text, char *letters)
{
    size_t used = 0;
    const char *at = pieces;

    for (;;) {
        const char *end = strchr(at, '~');
        size_t length = end != NULL ? conv_size(end - at) : strlen(at);

        if (length > 0 && at[0] == '\n') {
            text[used] = '\n';
            letters[used] = '\n';
            used++;
        } else if (length > 0) {
            memcpy(text + used, at + 1, length - 1);
            memset(letters + used, at[0], length - 1);
            used += length - 1;
        }
        if (end == NULL) {
            break;
        }
        at = end + 1;
    }
    text[used] = '\0';
    letters[used] = '\0';
}


static void
test_scanner(void)
{
    size_t i;

    for (i = 0; i < sizeof scan_cases / sizeof scan_cases[0]; i++) {
        const struct language *lang = find(scan_cases[i].language);
        struct lang_state state;
        char text[400];
        char letters[400];
        const char *lines = text;
        const char *want = letters;

        memset(&state, 0, sizeof state);
        split_case(scan_cases[i].pieces, text, letters);
        if (lang == NULL) {
            continue;
        }
        for (;;) {
            const char *end = strchr(lines, '\n');
            size_t length = end != NULL ? conv_size(end - lines) :
                strlen(lines);
            char line[400];
            char expected[400];
            char got[400];

            memcpy(line, lines, length);
            line[length] = '\0';
            memcpy(expected, want, length);
            expected[length] = '\0';
            role_letters(lang, &state, line, got);
            if (strcmp(got, expected) != 0) {
                printf("FAILED scan case %lu (%s): \"%s\"\n  got  %s\n"
                       "  want %s\n", i,
                       scan_cases[i].language, line, got, expected);
                failures++;
            }
            if (end == NULL) {
                break;
            }
            lines = end + 1;
            want += length + 1;
        }
    }
}


/* The state at the end of a line, and a scan which only wants the state. */
static void
test_scan_state(void)
{
    const struct language *c = find("c");
    const struct language *python = find("python");
    const struct language *rust = find("rust");
    struct lang_state state;

    memset(&state, 0, sizeof state);
    lang_scan_line(c, &state, "x /* open", 9, NULL);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    CHECK(state.depth == 1);
    lang_scan_line(c, &state, "still", 5, NULL);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    lang_scan_line(c, &state, "end */ y", 8, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    CHECK(state.depth == 0);
    lang_scan_line(c, &state, "#define X \\", 11, NULL);
    CHECK(state.preprocessor == 1);
    lang_scan_line(c, &state, "y", 1, NULL);
    CHECK(state.preprocessor == 0);
    lang_scan_line(c, &state, "// c \\", 6, NULL);
    CHECK(state.mode == LANG_MODE_LINE_COMMENT);
    lang_scan_line(c, &state, "d", 1, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    lang_scan_line(c, &state, "s = \"a\\", 7, NULL);
    CHECK(state.mode == LANG_MODE_STRING);
    lang_scan_line(c, &state, "b\"", 2, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    lang_scan_line(python, &state, "s = \"\"\"a", 8, NULL);
    CHECK(state.mode == LANG_MODE_STRING);
    lang_scan_line(python, &state, "b\"\"\" + 1", 8, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    memset(&state, 0, sizeof state);
    lang_scan_line(rust, &state, "/* a /* b", 9, NULL);
    CHECK(state.depth == 2);
    lang_scan_line(rust, &state, "*/ c", 4, NULL);
    CHECK(state.depth == 1);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    lang_scan_line(rust, &state, "*/", 2, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    /* A region (an attribute) carries its depth, and a pragma its mode. */
    memset(&state, 0, sizeof state);
    lang_scan_line(rust, &state, "#[a(b[", 6, NULL);
    CHECK(state.mode == LANG_MODE_REGION);
    CHECK(state.depth == 2);
    lang_scan_line(rust, &state, "]", 1, NULL);
    CHECK(state.mode == LANG_MODE_REGION);
    CHECK(state.depth == 1);
    lang_scan_line(rust, &state, "] x", 3, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    CHECK(state.depth == 0);
    lang_scan_line(find("ada"), &state, "pragma A (", 10, NULL);
    CHECK(state.mode == LANG_MODE_REGION);
    lang_scan_line(find("ada"), &state, "B);", 3, NULL);
    CHECK(state.mode == LANG_MODE_NORMAL);
    memset(&state, 0, sizeof state);
    lang_scan_line(find("lazarus"), &state, "{$IFDEF X", 9, NULL);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    CHECK(state.index == 0);
    lang_scan_line(find("lazarus"), &state, "}(* a", 5, NULL);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    CHECK(state.index == 3);
    memset(&state, 0, sizeof state);
    lang_scan_line(find("oberon"), &state, "(* a (* b", 9, NULL);
    CHECK(state.depth == 2);
    /* An empty line keeps the state. */
    memset(&state, 0, sizeof state);
    lang_scan_line(c, &state, "/*", 2, NULL);
    lang_scan_line(c, &state, "", 0, NULL);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
}


/* Nothing after the last column of the text of a fixed form counts. */
static void
test_text_end(void)
{
    const struct language *cobol = find("cobol");
    const struct language *fortran = find("fortran");
    struct lang_state state;
    char line[100];
    char want[100];
    char got[100];

    memset(line, ' ', 72);
    memcpy(line + 72, "MOVE", 4);
    line[76] = '\0';
    memset(want, '.', 72);
    memcpy(want + 72, "cccc", 4);
    want[76] = '\0';
    memset(&state, 0, sizeof state);
    role_letters(cobol, &state, line, got);
    CHECK_TEXT(got, want);
    memset(&state, 0, sizeof state);
    role_letters(fortran, &state, line, got);
    CHECK_TEXT(got, want);
    memset(line, ' ', 71);
    line[71] = 'Q';
    line[72] = 'Z';
    line[73] = '\0';
    memset(want, '.', 72);
    want[72] = 'c';
    want[73] = '\0';
    memset(&state, 0, sizeof state);
    role_letters(cobol, &state, line, got);
    CHECK_TEXT(got, want);
}


/* UTF-8 in strings and comments passes through the scanner. */
static void
test_scan_utf8(void)
{
    const struct language *c = find("c");
    struct lang_state state;
    char got[100];

    memset(&state, 0, sizeof state);
    role_letters(c, &state, "s = \"\xc3\xa9\xe2\x82\xac\"; // \xc3\xa9", got);
    CHECK_TEXT(got, "....sssssss..ccccc");
    memset(&state, 0, sizeof state);
    role_letters(c, &state, "caf\xc3\xa9 = 1;", got);
    CHECK_TEXT(got, "........n.");
    memset(&state, 0, sizeof state);
    role_letters(c, &state, "\xc3\xa9if", got);
    CHECK_TEXT(got, "....");
}


/* ---- Routines ---- */

struct routine_case {
    const char *language;
    const char *text;
    const char *expected;   /* name:line, separated by blanks. */
};


static const struct routine_case routine_cases[] = {
    { "c", "int main(void)\n{\n    return 0;\n}\n", "main:1" },
    { "c", "static int\nfoo(int a,\n    int b)\n{\n    bar(a);\n}\n"
      "void baz(void) { }\n", "foo:2 baz:7" },
    { "c", "int x = f(1);\nint y;\nstruct s { int a; };\n", "" },
    { "c", "void f(void);\nvoid g(void)\n{\n    if (x) {\n        h();\n"
      "    }\n}\n", "g:2" },
    { "c", "void C::method(int a) const\n{\n}\nC::~C()\n{\n}\n",
      "C::method:1 C::~C:4" },
    { "c", "/* int hidden(void) { */\nvoid shown(void) { }\n", "shown:2" },
    { "c", "char *s = \"f(x) {\";\nvoid g() {\n}\n", "g:2" },
    { "python", "def a():\n    pass\nclass B:\n    def c(self):\n"
      "        pass\n", "a:1 B:3 c:4" },
    { "python", "s = '''\ndef hidden():\n'''\n", "" },
    { "shell", "f() {\n  echo\n}\nfunction g {\n  echo\n}\n"
      "function h() {\n}\nif x; then\n  echo\nfi\n", "f:1 g:4 h:7" },
    { "rust", "fn a() {}\nimpl X {\n    fn b(&self) {}\n}\n", "a:1 b:3" },
    { "go", "func a() {}\nfunc (r *T) b() {}\nfunc (r T) c(x int) int {\n}\n",
      "a:1 b:2 c:3" },
    { "java", "class A {\n    void f() {\n        if (x) {\n        }\n"
      "        g();\n    }\n    int h(int a) throws E {\n    }\n}\n",
      "f:2 h:7" },
    { "javascript", "function a() {}\nclass B {}\nvar c = function() {};\n",
      "a:1 B:2" },
    { "pascal", "program P;\nPROCEDURE Foo;\nbegin\nend;\n"
      "function Bar: integer;"
      "\nbegin\nend;\n", "Foo:2 Bar:5" },
    { "modula2", "MODULE M;\nPROCEDURE A;\nBEGIN\nEND A;\nEND M.\n",
      "A:2" },
    { "ada", "procedure Main is\nbegin\n  null;\nend Main;\n", "Main:1" },
    { "basic", "SUB Foo\nEND SUB\nFUNCTION Bar\nEND FUNCTION\n"
      "", "Foo:1 Bar:3" },
    { "fortran", "      PROGRAM T\n      CALL S\n      END\n"
      "      SUBROUTINE S\n      END\n", "T:1 S:4" },
    { "zig", "pub fn a() void {}\nconst S = struct {\n"
      "    fn b() void {}\n};\n", "a:1 b:3" },
    { "csharp", "namespace N\n{\n    class A\n    {\n        void F()\n"
      "        {\n            if (x)\n            {\n            }\n"
      "            G();\n        }\n    }\n}\n", "F:5" },
    { "swift", "func a() {}\nclass B {\n    func c<T>(_ x: T) {}\n}\n",
      "a:1 c:3" },
    { "zig", "const V = fn (u8) void;\nfn v(f: fn (u8) T) void {}\n",
      "v:2" },
    { "csharp", "namespace N;\nclass A\n{\n    void F()\n    {\n"
      "        var x = new List<int>().Where(y)\n        var o = new T()\n"
      "        {\n        };\n    }\n    [Obsolete(\"x\")]\n"
      "    public int P\n    {\n    }\n}\n", "F:4" },
    { "dart", "void a() {}\nclass B {\n  int c(int x) async {\n"
      "    if (x) {\n    }\n    d();\n  }\n}\n", "a:1 c:3" },
    { "d", "module m;\nvoid a() {}\nint b(int x)\n{\n    if (x) {\n    }\n"
      "    return c(x);\n}\nclass C(T) : B\n{\n    this(int y) {}\n"
      "    ~this() {}\n    @property int d() const\n    {\n        "
      "foreach (e; f) {\n        }\n    }\n}\n",
      "a:2 b:3 C:9 this:11 ~this:12 d:13" },
    { "d", "T f(T)(T x) if (isFoo!T)\n{\n    synchronized (this) {\n    }\n"
      "    scope (exit) g();\n    version (X) {\n    }\n}\n"
      "unittest\n{\n    assert(a == b);\n}\n", "f:1" },
    { "systemc", "SC_MODULE(Adder)\n{\n    SC_CTOR(Adder)\n    {\n"
      "        SC_METHOD(add);\n    }\n    void add()\n    {\n"
      "        if (x) {\n        }\n    }\n};\n"
      "int sc_main(int argc, char **argv)\n{\n    sc_start();\n}\n",
      "SC_CTOR:3 add:7 sc_main:13" },
    { "algol68", "PROC a = VOID: SKIP;\nPROC b = (INT x) INT:\nBEGIN\n"
      "    x\nEND;\nproc c = VOID: skip;\n", "a:1 b:2 c:6" },
    { "text", "def f():\n", "" },
    { "json", "{\"a\": 1}\n", "" }
};


static int
routines_are(const struct language *lang, const char *text,
             const char *expected, char *got, size_t size)
{
    struct buffer *buffer = buffer_new();
    struct lang_an an;
    struct lang_routine *routines = NULL;
    size_t count = 0;
    size_t i;
    size_t used = 0;

    got[0] = '\0';
    if (buffer == NULL || buffer_load_bytes(buffer, text, strlen(text)) != 0) {
        return 0;
    }
    lang_an_init(&an);
    lang_an_bind(&an, lang, buffer);
    CHECK(lang_routines(&an, &routines, &count) == 0);
    for (i = 0; i < count; i++) {
        used += conv_size(snprintf(got + used, size - used, "%s%s:%lu",
                                  i > 0 ? " " : "", routines[i].name,
                                  routines[i].line + 1));
    }
    free(routines);
    lang_an_free(&an);
    buffer_free(buffer);

    return strcmp(got, expected) == 0;
}


static void
test_routines(void)
{
    size_t i;

    for (i = 0; i < sizeof routine_cases / sizeof routine_cases[0]; i++) {
        char got[300];

        if (routines_are(find(routine_cases[i].language),
                         routine_cases[i].text, routine_cases[i].expected,
                         got, sizeof got) == 0) {
            printf("FAILED routine case %lu (%s): got \"%s\", wanted \"%s\"\n",
                   i, routine_cases[i].language, got,
                   routine_cases[i].expected);
            failures++;
        }
    }
}


/* ---- The primitives ---- */

static char *
run(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    char text[600];

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, command, &result, &error) != 0) {
        macro_error_format(&error, text, sizeof text);
    } else if (result.type == MACRO_INT) {
        snprintf(text, sizeof text, "%ld", conv_long(result.i));
    } else if (result.type == MACRO_STRING) {
        snprintf(text, sizeof text, "%s", result.s);
    } else {
        snprintf(text, sizeof text, "void");
    }
    macro_value_clear(&result);

    return strdup(text);
}


static int
run_is(struct editor *editor, const char *command, const char *expected)
{
    char *got = run(editor, command);
    int same = strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s: got \"%s\", wanted \"%s\"\n", command, got,
               expected);
        failures++;
    }
    free(got);

    return same;
}


static void
start_editor(struct editor *editor, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
}


static void
test_primitives(void)
{
    struct editor editor;

    start_editor(&editor, "int a = 1; // c\nchar *s = \"x\";\n"
                 "void f(void)\n{\n}\n");
    run_is(&editor, "language_for_extension c", "c");
    run_is(&editor, "language_for_extension .py", "python");
    run_is(&editor, "language_for_extension x.rs", "rust");
    run_is(&editor, "language_for_extension nonesuch", "");
    run_is(&editor, "language_for_extension \"\"", "");
    /* Without a name the buffer is plain text. */
    run_is(&editor, "inq_language", "text");
    run_is(&editor, "set_language nonesuch", "0");
    run_is(&editor, "inq_language", "text");
    run_is(&editor, "set_language c", "1");
    run_is(&editor, "inq_language", "c");
    run_is(&editor, "language_setting \"\" tabs", "3");
    run_is(&editor, "language_setting python tabs", "4");
    run_is(&editor, "language_setting python use-tabs", "false");
    run_is(&editor, "language_setting go use-tabs", "true");
    run_is(&editor, "language_setting c indent-mode", "smart");
    run_is(&editor, "language_setting text indent-mode", "regular");
    run_is(&editor, "language_setting c template-keys", "tab");
    run_is(&editor, "language_setting c comment", "//");
    run_is(&editor, "language_setting c title", "C and C++");
    run_is(&editor, "language_setting c case-sensitive", "true");
    run_is(&editor, "language_setting pascal case-sensitive", "false");
    run_is(&editor, "language_setting c extensions",
           "c c++ cc cpp cxx h hh hpp hxx ino");
    run_is(&editor, "language_setting c nonesuch", "");
    run_is(&editor, "language_setting nonesuch tabs", "");
    run_is(&editor, "set_language \"\"", "1");
    run_is(&editor, "inq_language", "text");
    editor_free(&editor);
}


/* line_roles and routine_list need variables: a macro of a test module. */
static void
test_primitive_macros(void)
{
    struct editor editor;
    static const char module[] =
        "module probe {\n"
        "    string roles(int line)\n"
        "    {\n"
        "        string r;\n"
        "        line_roles(line, r);\n"
        "        return r;\n"
        "    }\n"
        "    string names(void)\n"
        "    {\n"
        "        list l;\n"
        "        int n;\n"
        "        n = routine_list(l);\n"
        "        string r;\n"
        "        sprintf(r, \"%d %s\", n, list_join(l, \",\"));\n"
        "        return r;\n"
        "    }\n"
        "    string all(void)\n"
        "    {\n"
        "        list l;\n"
        "        language_names(l);\n"
        "        return list_join(l, \" \");\n"
        "    }\n"
        "}\n";
    struct macro_error error;

    start_editor(&editor, "int a = 1; // c\nchar *s = \"x\";\n"
                 "void f(void)\n{\n}\nint g(void) { return 0; }\n");
    CHECK(macro_load_string(editor.engine, "probe.cb", module,
                            sizeof module - 1, &error) == 0);
    run_is(&editor, "set_language c", "1");
    run_is(&editor, "probe::roles 1", "kkk.....n..cccc");
    run_is(&editor, "probe::roles 2", "kkkk......sss.");
    run_is(&editor, "probe::roles 99", "");
    run_is(&editor, "probe::names", "2 f,3,g,6");
    run_is(&editor, "probe::all",
           "ada algol68 basic batch c cb cobol csharp d dart eiffel forth "
           "fortran go "
           "html java "
           "javascript json keys lazarus lisp modula2 oberon pascal perl php "
           "pl1 powershell prolog python r rust shell swift systemc text "
           "verilog "
           "vhdl xml zig");
    run_is(&editor, "set_language text", "1");
    run_is(&editor, "probe::roles 1", "........n......");
    run_is(&editor, "probe::names", "0 ");
    editor_free(&editor);
}


/* The longest content of a character constant. */
static void
test_character_max(void)
{
    const char *text =
        "language q\ncharacter \"'\" \"'\" escape \"\\\\\" max 3\n";
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);
    struct lang_state state;
    char got[100];

    CHECK(lang != NULL);
    if (lang == NULL) {
        return;
    }
    {
        static const char *const texts[] = {
            "'a'", "'\\a'", "'\\ab'", "'\\abc'", "'ab'", "''", "'x",
            "'\xc3\xa9'", "'\\'", "'\\''"
        };
        static const char *const wanted[] = {
            "hhh", "hhhh", "hhhhh", "......", "....", "..", "..",
            "hhhh", "...", "hhhh"
        };
        size_t i;

        for (i = 0; i < sizeof texts / sizeof texts[0]; i++) {
            memset(&state, 0, sizeof state);
            role_letters(lang, &state, texts[i], got);
            if (strlen(got) != strlen(wanted[i]) ||
                strcmp(got, wanted[i]) != 0) {
                printf("FAILED character case %lu: %s got %s wanted %s\n",
                       i, texts[i], got, wanted[i]);
                failures++;
            }
        }
    }
    lang_free(lang);
}


/* The option "doubled": the closing mark twice stays in the string, also
 * in a region, where a string hides the closing mark of the region. */
static void
test_doubled(void)
{
    const char *text =
        "language q\nstring \"'\" \"'\" doubled\nregion \"<\" \">\"\n";
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);
    struct lang_state state;
    char got[100];

    CHECK(lang != NULL);
    if (lang == NULL) {
        return;
    }
    CHECK(lang->strings[0].doubled == 1);
    memset(&state, 0, sizeof state);
    role_letters(lang, &state, "'a''>' x <'b''>' c> d", got);
    CHECK_TEXT(got, "ssssss...pppppppppp..");
    lang_free(lang);
}


/* The language follows the name of the file of the buffer. */
static void
test_detection(void)
{
    struct editor editor;
    char root[300];
    char path[400];
    char message[200];
    const char *tmp = getenv("TMPDIR");

    snprintf(root, sizeof root, "%s/lang-detect-XXXXXX",
             tmp != NULL ? tmp : "/tmp");
    CHECK(mkdtemp(root) != NULL);
    start_editor(&editor, "");
    snprintf(path, sizeof path, "%s/a.c", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "c");
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 3);
    snprintf(path, sizeof path, "%s/b.py", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "python");
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 4);
    /* A language which was chosen stays when the file changes. */
    run_is(&editor, "set_language rust", "1");
    snprintf(path, sizeof path, "%s/c.go", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "rust");
    /* An empty name goes back to the name of the file. */
    run_is(&editor, "set_language \"\"", "1");
    run_is(&editor, "inq_language", "go");
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 4);
    snprintf(path, sizeof path, "%s/README", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "text");
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 8);
    snprintf(path, sizeof path, "%s/d.unknown", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "text");
    snprintf(path, sizeof path, "%s/e.cbl", root);
    editor_open(&editor, path, message, sizeof message);
    run_is(&editor, "inq_language", "cobol");
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 7);
    CHECK(buffer_next_tab_stop(editor.buffer, 7) == 11);
    editor_free(&editor);
    rmdir(root);
}


/* Odd text: NUL bytes, a very long line, very many brackets on a line. */
static void
test_robust(void)
{
    struct buffer *buffer = buffer_new();
    struct lang_an an;
    const unsigned char *roles;
    size_t length;
    size_t line;
    size_t offset;
    size_t count = 0;
    struct lang_routine *routines = NULL;
    char *big;
    size_t i;

    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, "a\0b(c)\ns = \"\0\"; // \0\n{\n"
      "", 24) == 0);
    lang_an_init(&an);
    lang_an_bind(&an, find("c"), buffer);
    length = lang_an_roles(&an, 0, &roles);
    CHECK(length == 6 && roles != NULL);
    CHECK(roles[1] == LANG_NORMAL);
    length = lang_an_roles(&an, 1, &roles);
    CHECK(length == 13 && roles != NULL);
    CHECK(roles[6] == LANG_STRING && roles[11] == LANG_COMMENT);
    CHECK(lang_match_bracket(&an, 0, 3, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    CHECK(offset == 5);
    for (i = 0; i < 4; i++) {
        CHECK(lang_calc_indent(&an, i) <= 3);
    }
    CHECK(lang_routines(&an, &routines, &count) == 0);
    free(routines);

    /* The search in ranges of lines gives what the whole search gives. */
    {
        struct lang_routine_job job;
        struct lang_routine *whole = NULL;
        size_t whole_count = 0;
        size_t step = 0;

        memset(&job, 0, sizeof job);
        CHECK(lang_routines(&an, &whole, &whole_count) == 0);
        while (lang_routines_done(&an, &job) == 0 && step < 100) {
            CHECK(lang_routines_range(&an, &job, 1) == 0);
            step++;
        }
        CHECK(step >= 1);
        CHECK(job.found == whole_count);
        free(job.list);
        free(whole);
    }
    CHECK(lang_an_roles(&an, 99, &roles) == 0 && roles == NULL);
    lang_an_free(&an);
    buffer_free(buffer);

    /* One line of 300000 bytes with 200 open braces. */
    big = malloc(300010);
    CHECK(big != NULL);
    memset(big, 'x', 300000);
    memset(big, '{', 200);
    big[300000] = '\n';
    big[300001] = 'y';
    buffer = buffer_new();
    CHECK(buffer != NULL && buffer_load_bytes(buffer, big, 300002) == 0);
    free(big);
    lang_an_init(&an);
    lang_an_bind(&an, find("c"), buffer);
    CHECK(lang_calc_indent(&an, 1) > 0);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_NONE);
    CHECK(lang_routines(&an, &routines, &count) == 0);
    free(routines);
    lang_an_free(&an);
    buffer_free(buffer);
}


/* The analysis of a buffer: states, and a change of the buffer. */
static void
test_analysis(void)
{
    struct buffer *buffer = buffer_new();
    struct lang_an an;
    struct lang_state state;
    const unsigned char *roles;

    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, "a /* b\nc\nd */ e\n", 16) == 0);
    lang_an_init(&an);
    lang_an_bind(&an, find("c"), buffer);
    state = lang_an_state(&an, 0);
    CHECK(state.mode == LANG_MODE_NORMAL);
    state = lang_an_state(&an, 1);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    state = lang_an_state(&an, 2);
    CHECK(state.mode == LANG_MODE_BLOCK_COMMENT);
    state = lang_an_state(&an, 3);
    CHECK(state.mode == LANG_MODE_NORMAL);
    state = lang_an_state(&an, 50);
    CHECK(state.mode == LANG_MODE_NORMAL);
    /* The same buffer with a change in the first line. */
    CHECK(buffer_replace(buffer, 0, 2, 0, 4, "", 0) == 0);
    lang_an_bind(&an, find("c"), buffer);
    state = lang_an_state(&an, 1);
    CHECK(state.mode == LANG_MODE_NORMAL);
    CHECK(lang_an_roles(&an, 2, &roles) == 6);
    CHECK(roles[0] == LANG_NORMAL);
    /* Another language for the same buffer gives another state. */
    lang_an_bind(&an, find("python"), buffer);
    state = lang_an_state(&an, 1);
    CHECK(state.mode == LANG_MODE_NORMAL);
    lang_an_free(&an);
    buffer_free(buffer);
}


int
main(void)
{
    char dir[600];

    lang_set_init(&set);
    snprintf(dir, sizeof dir, "%s/lang", LMSB_MACROS_SOURCE);
    lang_set_scan(&set, dir);
    test_bad_data();
    test_first_line_words();
    test_good_data();
    test_scanner_directives();
    test_set();
    test_fields();
    test_set_scan();
    test_tabs();
    test_scanner();
    test_scan_state();
    test_scan_utf8();
    test_text_end();
    test_routines();
    test_primitives();
    test_primitive_macros();
    test_character_max();
    test_doubled();
    test_detection();
    test_robust();
    test_analysis();
    lang_set_free(&set);
    if (failures != 0) {
        printf("test_lang: %d failures\n", failures);

        return 1;
    }
    printf("test_lang: all checks passed\n");

    return 0;
}
