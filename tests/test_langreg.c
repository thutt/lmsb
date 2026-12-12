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
 * Unit test of the registry of languages (src/langreg.c): the globs, the
 * modelines, the interpreters, the order of the rules, the conflicts between
 * languages, the parameters and their configuration, and the removal of
 * trailing blanks.  No display and no editor are needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "lang.h"
#include "langreg.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct lang_set set;


static struct buffer *
make_buffer(const char *text)
{
    struct buffer *buffer = buffer_new();

    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);

    return buffer;
}


/* The configuration of a test: the key/value pairs in a table. */
struct pair {
    const char *key;
    const char *value;
};

static const struct pair *config_table;
static size_t config_count;


static const char *
lookup(void *context, const char *key)
{
    size_t i;

    LMSB_UNUSED(context);
    for (i = 0; i < config_count; i++) {
        if (strcmp(config_table[i].key, key) == 0) {
            return config_table[i].value;
        }
    }

    return NULL;
}


static void
configure(const struct pair *table, size_t count)
{
    config_table = table;
    config_count = count;
}


/* Check the language and the source which the registry finds. */
static void
expect(const char *path, const char *text, const char *name,
       const char *source)
{
    struct buffer *buffer = make_buffer(text);
    enum lang_source how = LANG_SOURCE_DEFAULT;
    const struct language *lang = lang_registry_detect(&set, path, buffer,
                                                       lookup, NULL, &how);

    if (name[0] == '\0') {
        if (lang != NULL || how != LANG_SOURCE_NONE) {
            printf("FAILED %s: found %s by %s, wanted none\n", path,
                   lang != NULL ? lang->name : "(null)",
                   lang_source_name(how));
            failures++;
        }
    } else if (lang == NULL || strcmp(lang->name, name) != 0 ||
               strcmp(lang_source_name(how), source) != 0) {
        printf("FAILED %s: found %s by %s, wanted %s by %s\n", path,
               lang != NULL ? lang->name : "(null)", lang_source_name(how),
               name, source);
        failures++;
    }
    buffer_free(buffer);
}


static void
test_globs(void)
{
    CHECK(lang_glob_match("*.c", "a.c") != 0);
    CHECK(lang_glob_match("*.c", "a.cc") == 0);
    CHECK(lang_glob_match("a?c", "abc") != 0);
    CHECK(lang_glob_match("a?c", "ac") == 0);
    CHECK(lang_glob_match("[ab].x", "b.x") != 0);
    CHECK(lang_glob_match("[ab].x", "c.x") == 0);
    CHECK(lang_glob_match("*/debian/changelog", "/p/debian/changelog") != 0);
    CHECK(lang_glob_match("README.*", "README") == 0);
    CHECK(lang_glob_weight("*.c") == 2);
    CHECK(lang_glob_weight("a?c*") == 2);
    CHECK(lang_glob_weight("*") == 0);
    CHECK(lang_glob_weight("Makefile") == 8);
}


static void
test_names(void)
{
    CHECK(lang_set_find_name(&set, "c") != NULL);
    CHECK(lang_set_find_name(&set, "C++") == lang_set_find_name(&set, "c"));
    CHECK(lang_set_find_name(&set, "PYTHON") ==
          lang_set_find_name(&set, "python"));
    CHECK(lang_set_find_name(&set, "typescript") ==
          lang_set_find_name(&set, "javascript"));
    CHECK(lang_set_find_name(&set, "delphi") ==
          lang_set_find_name(&set, "lazarus"));
    CHECK(lang_set_find_name(&set, "klingon") == NULL);
    CHECK(lang_set_find_name(&set, "") == NULL);
}


static void
test_files(void)
{
    configure(NULL, 0);
    expect("x.c", "", "c", "extension");
    expect("/a/b/x.CC", "", "c", "extension");
    expect("x.py", "", "python", "extension");
    expect("x.PY", "", "python", "extension");
    expect("SConstruct", "", "python", "filename");
    expect("/src/wscript", "", "python", "filename");
    expect("README", "", "text", "filename");
    expect("go.mod", "", "go", "filename");
    expect("PKGBUILD", "", "shell", "pattern");
    expect("/home/u/.bash_aliases", "", "shell", "pattern");
    expect("/home/u/.zshenv", "", "shell", "pattern");
    expect("README.first", "", "text", "pattern");
    expect("config.h.in", "", "c", "pattern");
    expect("x.ebuild", "", "shell", "pattern");
    expect("x.zzz", "", "", "");
    expect("Makefile", "", "", "");
    expect("", "", "", "");
    expect("dir.c/plain", "", "", "");
    expect("x.", "", "", "");
}


static void
test_interpreters(void)
{
    configure(NULL, 0);
    expect("run", "#!/bin/sh\necho\n", "shell", "interpreter");
    expect("run", "#!/bin/bash -e\n", "shell", "interpreter");
    expect("run", "#!  /usr/bin/env python3\n", "python", "interpreter");
    expect("run", "#!/usr/bin/python3.11\n", "python", "interpreter");
    expect("run", "#!/usr/bin/env -S node --flag\n", "javascript",
           "interpreter");
    expect("run", "#!/usr/bin/env FOO=1 bash\n", "shell", "interpreter");
    expect("run", "#!/usr/bin/env\n", "", "");
    expect("run", "#!\n", "", "");
    expect("run", "#!/usr/bin/unknownprog\n", "", "");
    expect("run", "#!/usr/bin/Python\n", "", "");
    expect("run", "\n#!/bin/sh\n", "", "");
    expect("run", "# !/bin/sh\n", "", "");

    /* A file name rule is stronger than the interpreter. */
    expect("x.py", "#!/bin/sh\n", "python", "extension");
    expect("x.zzz", "#!/bin/sh\n", "shell", "interpreter");
}


static void
test_modelines(void)
{
    char lines[2048];
    size_t i;

    configure(NULL, 0);
    expect("x.c", "int x;\n/* vim: set ft=python: */\n", "python",
           "modeline");
    expect("x.py", "# -*- mode: c++ -*-\n", "c", "modeline");
    expect("x.py", "# -*- Rust -*-\n", "rust", "modeline");
    expect("x.py", "# -*- coding: utf-8; mode: go; -*-\n", "go", "modeline");
    expect("x.c", "// lmsb: language=rust\n", "rust", "modeline");
    expect("x.c", "// lmsb: lang=go\n", "go", "modeline");
    expect("x.c", "# vi: filetype=shell\n", "shell", "modeline");
    expect("x.c", "# ex: syntax=json\n", "json", "modeline");
    expect("x.c", "# vim: sw=4 ts=4 ft=xml\n", "xml", "modeline");
    expect("x.c", "# -*- mode: klingon -*-\n", "c", "extension");
    expect("x.c", "# -*- coding: utf-8 -*-\n", "c", "extension");
    expect("x.c", "# vim: ft=klingon\n", "c", "extension");
    expect("x.c", "# vim: tabstop=4\n", "c", "extension");
    expect("x.c", "# gravim: ft=python\n", "c", "extension");
    expect("x.c", "# lmsb: ft=python\n", "c", "extension");
    expect("x.c", "# vim: language=python\n", "c", "extension");
    expect("x.c", "# -*- mode: python\n", "c", "extension");

    /* The first five and the last five lines are looked at. */
    lines[0] = '\0';
    for (i = 0; i < 20; i++) {
        char one[64];

        if (i == 4) {
            snprintf(one, sizeof one, "# vim: ft=python\n");
        } else if (i == 5) {
            snprintf(one, sizeof one, "# vim: ft=rust\n");
        } else if (i == 16) {
            snprintf(one, sizeof one, "# vim: ft=go\n");
        } else {
            snprintf(one, sizeof one, "line %lu\n", i);
        }
        strcat(lines, one);
    }
    expect("x.c", lines, "python", "modeline");
    lines[0] = '\0';
    for (i = 0; i < 20; i++) {
        char one[64];

        snprintf(one, sizeof one, "%s\n", i == 5 ? "# vim: ft=rust" :
                 i == 15 ? "# vim: ft=go" : "plain");
        strcat(lines, one);
    }
    expect("x.c", lines, "go", "modeline");
    lines[0] = '\0';
    for (i = 0; i < 20; i++) {
        char one[64];

        snprintf(one, sizeof one, "%s\n", i == 5 ? "# vim: ft=rust" :
                 i == 14 ? "# vim: ft=go" : "plain");
        strcat(lines, one);
    }
    expect("x.c", lines, "c", "extension");
}


static void
test_configuration(void)
{
    static const struct pair table[] = {
        { "lang::ext::xyz", "python" },
        { "lang::ext::c", "rust" },
        { "lang::file::Makefile", "shell" },
        { "lang::file::x.py", "klingon" },
        { "lang::ext::up", "go" }
    };

    configure(table, sizeof table / sizeof table[0]);
    expect("a.xyz", "", "python", "config-extension");
    expect("a.XYZ", "", "python", "config-extension");
    expect("a.c", "", "rust", "config-extension");
    expect("Makefile", "", "shell", "config-name");
    expect("/p/Makefile", "", "shell", "config-name");
    expect("x.py", "", "python", "extension");
    expect("a.UP", "", "go", "config-extension");
    expect("a.c", "// vim: ft=python\n", "python", "modeline");
    expect("a.h", "", "c", "extension");
    configure(NULL, 0);
    expect("a.c", "", "c", "extension");
}


/* Two languages which want the same file, the way the data says it. */
static struct language *
parse(const char *text)
{
    char error[200];
    struct language *lang = lang_parse(text, strlen(text), error,
                                       sizeof error);

    if (lang == NULL) {
        printf("FAILED: %s\n", error);
        failures++;
    }

    return lang;
}


static void
test_conflicts(void)
{
    struct lang_set own;

    lang_set_init(&own);
    CHECK(lang_set_add(&own, parse("language alpha\nextensions zz\n"
                                   "filenames Zfile\n"
                                   "patterns \"*.z*\" \"w*\" \"*.q?\" "
                                   "\"*/zdir/*\"\n"
                                   "interpreters zsh\n")) == 0);
    CHECK(lang_set_add(&own, parse("language beta\nextensions zz ww\n"
                                   "filenames Zfile\n"
                                   "patterns \"*.zz\" \"*.w?\" \"*.?q\"\n"
                                   "interpreters zsh\n")) == 0);
    CHECK(lang_set_add(&own, parse("language gamma\nextensions yy\n")) == 0);
    CHECK(lang_set_add(&own, parse("language delta\nextensions yy\n")) == 0);
    configure(NULL, 0);
    {
        struct buffer *buffer = make_buffer("#!/bin/zsh\n");
        enum lang_source how;
        const struct language *lang;

        lang = lang_registry_detect(&own, "q.zz", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "beta") == 0);
        CHECK(how == LANG_SOURCE_PATTERN);
        lang = lang_registry_detect(&own, "q.zy", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_PATTERN);
        lang = lang_registry_detect(&own, "Zfile", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_FILENAME);
        lang = lang_registry_detect(&own, "/p/zdir/file", buffer, NULL, NULL,
                                    &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_PATTERN);
        lang = lang_registry_detect(&own, "/p/ydir/file", NULL, NULL, NULL,
                                    &how);
        CHECK(lang == NULL);
        lang = lang_registry_detect(&own, "q.yy", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "gamma") == 0);
        CHECK(how == LANG_SOURCE_EXTENSION);
        lang = lang_registry_detect(&own, "q.qq", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_PATTERN);
        lang = lang_registry_detect(&own, "q.ww", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "beta") == 0);
        lang = lang_registry_detect(&own, "wx", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_PATTERN);
        lang = lang_registry_detect(&own, "none", buffer, NULL, NULL, &how);
        CHECK(lang != NULL && strcmp(lang->name, "alpha") == 0);
        CHECK(how == LANG_SOURCE_INTERPRETER);
        lang = lang_registry_detect(&own, "none", NULL, NULL, NULL, &how);
        CHECK(lang == NULL && how == LANG_SOURCE_NONE);
        lang = lang_registry_detect(&own, "none", NULL, NULL, NULL, NULL);
        CHECK(lang == NULL);
        buffer_free(buffer);
    }
    lang_set_free(&own);
}


static void
test_parse(void)
{
    char error[200];
    static const char *const bad[] = {
        "language x\nindent-width 0\n",
        "language x\nindent-width 33\n",
        "language x\nindent-width many\n",
        "language x\nindent-open-brace yes\n",
        "language x\nindent-begin-end 1\n",
        "language x\nbrace-style own-line\n",
        "language x\ntrim-on-save maybe\n",
        "language x\npatterns\n",
        "language x\nhook\n"
    };
    size_t i;
    struct language *lang;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(lang_parse(bad[i], strlen(bad[i]), error, sizeof error) ==
              NULL);
        CHECK(error[0] != '\0');
    }
    lang = parse("language x\nindent-width 2\ntabs 8\ntrim-on-save true\n"
                 "indent-open-brace true\nindent-block-end true\n"
                 "hook \"mod::name 1\"\naliases a b\n");
    if (lang != NULL) {
        CHECK(lang->indent_width == 2 && lang->tabs == 8);
        CHECK(lang->trim_on_save == 1);
        CHECK(lang->indent_flag[LANG_INDENT_OPEN_BRACE] == 1);
        CHECK(lang->indent_flag[LANG_INDENT_BLOCK_END] == 1);
        CHECK(lang->indent_flag[LANG_INDENT_CLOSE_BRACE] == 0);
        CHECK_TEXT(lang->hook, "mod::name 1");
        lang_free(lang);
    }
    lang = parse("language x\nhook mod::name\n");
    if (lang != NULL) {
        CHECK_TEXT(lang->hook, "mod::name");
        lang_free(lang);
    }
}


static void
test_no_jp4nt(void)
{
    struct language *lang = parse("language x\n");
    char value[64];
    char error[160];

    if (lang == NULL) {
        return;
    }
    CHECK(lang_param_get(lang, "jp4nt", value, sizeof value) == 0);
    CHECK(lang_param_set(lang, "jp4nt", "true", error, sizeof error) != 0);
    CHECK_TEXT(error, "the language \"x\" has no rules of 4NT");
    lang_free(lang);
}


/* The brace style and the colors of the classes (item C174). */
static void
test_brace_and_colors(void)
{
    struct language *lang = parse("language x\ntabs 4\nbrace-styles true\n");
    char value[64];
    char error[160];
    char line0[] = "if (\\c) {";
    char line1[] = ">x;";
    char line2[] = "} else {";
    char line3[] = ">y;";
    char line4[] = "}";
    char *template[] = { line0, line1, line2, line3, line4 };
    struct lang_brace_lines out;

    if (lang == NULL) {
        return;
    }
    CHECK(lang_param_get(lang, "brace-styles", value, sizeof value) != 0);
    CHECK_TEXT(value, "true");
    CHECK(lang_param_get(lang, "brace-style", value, sizeof value) != 0);
    CHECK_TEXT(value, "default");
    CHECK(lang_param_set(lang, "brace-style", "allman", error,
                         sizeof error) == 0);
    CHECK(lang->indent_flag[LANG_INDENT_OPEN_BRACE] == 0);
    CHECK(lang->indent_flag[LANG_INDENT_CLOSE_BRACE] == 0);
    CHECK(lang->indent_flag[LANG_INDENT_FUNCTION_BRACES] == 0);
    CHECK(lang_param_set(lang, "brace-style", "whitesmiths", error,
                         sizeof error) == 0);
    CHECK(lang->indent_flag[LANG_INDENT_OPEN_BRACE] == 1);
    CHECK(lang->indent_flag[LANG_INDENT_CLOSE_BRACE] == 1);
    CHECK(lang->indent_flag[LANG_INDENT_FUNCTION_BRACES] == 1);
    CHECK(lang_param_set(lang, "brace-style", "gnu", error, sizeof error) !=
          0);
    CHECK_TEXT(error, "unknown brace style \"gnu\" (default, knr, allman "
               "or whitesmiths)");
    CHECK(lang_param_get(lang, "brace-style", value, sizeof value) != 0);
    CHECK_TEXT(value, "whitesmiths");

    /* Every style on a template with an else. */
    lang_brace_apply(LANG_BRACE_KNR, template, 5, &out);
    CHECK(out.count == 5);
    CHECK_TEXT(out.line[0], "if (\\c) {");
    CHECK_TEXT(out.line[2], "} else {");
    lang_brace_apply(LANG_BRACE_ALLMAN, template, 5, &out);
    CHECK(out.count == 8);
    CHECK_TEXT(out.line[0], "if (\\c)");
    CHECK_TEXT(out.line[1], "{");
    CHECK_TEXT(out.line[2], ">x;");
    CHECK_TEXT(out.line[3], "}");
    CHECK_TEXT(out.line[4], "else");
    CHECK_TEXT(out.line[5], "{");
    CHECK_TEXT(out.line[6], ">y;");
    CHECK_TEXT(out.line[7], "}");
    lang_brace_apply(LANG_BRACE_WHITESMITHS, template, 5, &out);
    CHECK(out.count == 8);
    CHECK_TEXT(out.line[0], "if (\\c)");
    CHECK_TEXT(out.line[1], ">{");
    CHECK_TEXT(out.line[2], ">>x;");
    CHECK_TEXT(out.line[3], ">}");
    CHECK_TEXT(out.line[4], "else");
    CHECK_TEXT(out.line[5], ">{");
    CHECK_TEXT(out.line[6], ">>y;");
    CHECK_TEXT(out.line[7], ">}");

    /* The colors of the classes. */
    CHECK(lang_param_get(lang, "color-comment", value, sizeof value) != 0);
    CHECK_TEXT(value, "");
    CHECK(lang_param_set(lang, "color-comment", "#abc", error,
                         sizeof error) == 0);
    CHECK(lang_param_get(lang, "color-comment", value, sizeof value) != 0);
    CHECK_TEXT(value, "#aabbcc");
    CHECK(lang_param_set(lang, "color-keyword", "X11::salmon", error,
                         sizeof error) == 0);
    CHECK(lang_param_get(lang, "color-keyword", value, sizeof value) != 0);
    CHECK_TEXT(value, "#fa8072");
    CHECK(lang_param_set(lang, "color-string", "nonsense", error,
                         sizeof error) != 0);
    CHECK_TEXT(error, "expected #rrggbb, X11::name or none, not "
               "\"nonsense\"");
    CHECK(lang_param_get(lang, "color-string", value, sizeof value) != 0);
    CHECK_TEXT(value, "");
    CHECK(lang_param_set(lang, "color-comment", "none", error,
                         sizeof error) == 0);
    CHECK(lang_param_get(lang, "color-comment", value, sizeof value) != 0);
    CHECK_TEXT(value, "");
    lang_free(lang);
}


static void
test_parameters(void)
{
    struct language *lang = parse("language x\ntabs 4\ncontinuation ^\n"
                                  "jp4nt-separator ^\n");
    char value[64];
    char error[160];
    size_t i;

    if (lang == NULL) {
        return;
    }
    CHECK(lang_parameter_count == 22);
    for (i = 0; i < lang_parameter_count; i++) {
        CHECK(lang_param_get(lang, lang_parameter_names[i], value,
                             sizeof value) != 0);
    }
    CHECK(lang_param_get(lang, "nothing", value, sizeof value) == 0);
    CHECK(lang_param_get(lang, "tabs", value, sizeof value) != 0);
    CHECK_TEXT(value, "4");
    CHECK(lang_param_get(lang, "indent-width", value, sizeof value) != 0);
    CHECK_TEXT(value, "4");
    CHECK(lang_param_set(lang, "indent-width", "2", error, sizeof error) ==
          0);
    CHECK(lang->indent_width == 2);
    CHECK(lang_param_get(lang, "indent-width", value, sizeof value) != 0);
    CHECK_TEXT(value, "2");
    CHECK(lang_param_set(lang, "indent-width", "tabs", error, sizeof error) ==
          0);
    CHECK(lang->indent_width == 0);
    CHECK(lang_param_set(lang, "indent-width", "0", error, sizeof error) !=
          0);
    CHECK_TEXT(error, "indent-width must be from 1 to 32 or tabs, "
               "not \"0\"");
    CHECK(lang_param_set(lang, "indent-width", "x", error, sizeof error) !=
          0);
    CHECK(lang_param_set(lang, "tabs", "33", error, sizeof error) != 0);
    CHECK_TEXT(error, "tabs must be from 1 to 32, not \"33\"");
    CHECK(lang_param_set(lang, "tabs", "8", error, sizeof error) == 0);
    CHECK(lang->tabs == 8);
    lang_free(lang);

    /* New tabs replace a list of tab columns. */
    lang = parse("language y\ntab-columns 5 9\n");
    if (lang == NULL) {
        return;
    }
    CHECK(lang_next_tab_stop(lang, 0) == 4);
    CHECK(lang_param_set(lang, "tabs", "3", error, sizeof error) == 0);
    CHECK(lang_next_tab_stop(lang, 0) == 3);
    lang_free(lang);
    lang = parse("language x\ntabs 8\ncontinuation ^\njp4nt-separator ^\n");
    if (lang == NULL) {
        return;
    }
    CHECK(lang_param_set(lang, "tabs", "", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "tabs", "-4", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "tabs", "4x", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "use-tabs", "true", error, sizeof error) == 0);
    CHECK(lang->use_tabs == 1);
    CHECK(lang_param_set(lang, "use-tabs", "false", error, sizeof error) ==
          0);
    CHECK(lang->use_tabs == 0);

    /* No other spelling is a boolean. */
    CHECK(lang_param_set(lang, "use-tabs", "yes", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "use-tabs", "on", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "use-tabs", "1", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "use-tabs", "True", error, sizeof error) != 0);
    CHECK(lang->use_tabs == 0);
    CHECK(lang_param_set(lang, "use-tabs", "maybe", error, sizeof error) !=
          0);
    CHECK_TEXT(error, "expected true or false, not \"maybe\"");
    CHECK(lang_param_set(lang, "trim-on-save", "true", error,
                         sizeof error) == 0);
    CHECK(lang->trim_on_save == 1);
    CHECK(lang->use_tabs == 0);
    CHECK(lang_param_set(lang, "trim-on-save", "false", error, sizeof error) ==
          0);
    CHECK(lang->trim_on_save == 0);
    /* With the rules of 4NT, "^" separates commands and continues no line. */
    CHECK(lang_continuation(lang) == '^');
    CHECK(lang_param_set(lang, "jp4nt", "true", error, sizeof error) == 0);
    CHECK(lang_continuation(lang) == 0);
    CHECK(lang_param_get(lang, "jp4nt", value, sizeof value) != 0 &&
          strcmp(value, "true") == 0);
    CHECK(lang_param_set(lang, "jp4nt", "false", error, sizeof error) == 0);
    CHECK(lang_continuation(lang) == '^');
    CHECK(lang_param_set(lang, "jp4nt", "yes", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "indent-mode", "smart", error,
                         sizeof error) == 0);
    CHECK(lang->indent_mode == LANG_INDENT_SMART);
    CHECK(lang_param_set(lang, "indent-mode", "regular", error,
                         sizeof error) == 0);
    CHECK(lang->indent_mode == LANG_INDENT_REGULAR);
    CHECK(lang_param_set(lang, "indent-mode", "none", error,
                         sizeof error) == 0);
    CHECK(lang->indent_mode == LANG_INDENT_NONE);
    CHECK(lang_param_set(lang, "indent-mode", "clever", error,
                         sizeof error) != 0);
    for (i = 0; i < LANG_INDENT_FLAG_COUNT; i++) {
        const char *name = lang_indent_flag_names[i];

        CHECK(lang_param_get(lang, name, value, sizeof value) != 0);
        CHECK_TEXT(value, "false");
        CHECK(lang_param_set(lang, name, "true", error, sizeof error) == 0);
        CHECK(lang_param_get(lang, name, value, sizeof value) != 0);
        CHECK_TEXT(value, "true");
        CHECK(lang->indent_flag[i] == 1);
        CHECK(lang_param_set(lang, name, "false", error, sizeof error) == 0);
        CHECK(lang->indent_flag[i] == 0);
        CHECK(lang_param_set(lang, name, "yes", error, sizeof error) != 0);
        CHECK_TEXT(error, "expected true or false, not \"yes\"");
        CHECK(lang_param_set(lang, name, "1", error, sizeof error) != 0);
        CHECK(lang_param_set(lang, name, "on", error, sizeof error) != 0);
    }
    CHECK(lang_param_set(lang, "brace-position", "own-line", error,
                         sizeof error) != 0);
    CHECK_TEXT(error, "unknown parameter \"brace-position\"");
    CHECK(lang_param_set(lang, "brace-style", "own-line", error,
                         sizeof error) != 0);
    CHECK_TEXT(error, "unknown brace style \"own-line\" (default, knr, "
               "allman or whitesmiths)");
    CHECK(lang_param_set(lang, "word-chars", "$_", error, sizeof error) ==
          0);
    CHECK(lang_param_get(lang, "word-chars", value, sizeof value) != 0);
    CHECK_TEXT(value, "$_");
    CHECK(lang_param_set(lang, "word-chars", "", error, sizeof error) == 0);
    CHECK(lang->word_chars == NULL);
    CHECK(lang_param_set(lang, "hook", "mod::name", error, sizeof error) ==
          0);
    CHECK(lang_param_get(lang, "hook", value, sizeof value) != 0);
    CHECK_TEXT(value, "mod::name");
    CHECK(lang_param_set(lang, "hook", "", error, sizeof error) == 0);
    CHECK(lang->hook == NULL);
    CHECK(lang_param_set(lang, "colour", "red", error, sizeof error) != 0);
    CHECK_TEXT(error, "unknown parameter \"colour\"");
    lang_free(lang);
}


static void
test_apply_config(void)
{
    static const struct pair table[] = {
        { "lang::python::tabs", "2" },
        { "lang::python::trim-on-save", "false" },
        { "lang::c::use-tabs", "perhaps" },
        { "lang::c::indent-width", "5" },
        { "lang::go::indent-open-brace", "true" },
        { "lang::shell::hook", "mod::run" },
        { "lang::nolang::tabs", "9" },
        { "lang::text::word-chars", "'" }
    };
    struct lang_set own;
    char notes[512];
    char value[64];
    const struct language *lang;
    size_t wrong;

    lang_set_init(&own);
    lang_set_scan(&own, LMSB_MACROS_SOURCE "/lang");
    configure(table, sizeof table / sizeof table[0]);
    notes[0] = '\0';
    wrong = lang_apply_config(&own, lookup, NULL, notes, sizeof notes);
    CHECK(wrong == 1);
    CHECK(strstr(notes, "lang::c::use-tabs: expected true or false") != NULL);
    lang = lang_set_find(&own, "python");
    CHECK(lang != NULL && lang->tabs == 2 && lang->trim_on_save == 0);
    lang = lang_set_find(&own, "c");
    CHECK(lang != NULL && lang->indent_width == 5 && lang->use_tabs == 0);
    lang = lang_set_find(&own, "go");
    CHECK(lang != NULL && lang_param_get(lang, "indent-open-brace", value,
                                         sizeof value) != 0);
    CHECK_TEXT(value, "true");
    lang = lang_set_find(&own, "shell");
    CHECK(lang != NULL && lang->hook != NULL &&
          strcmp(lang->hook, "mod::run") == 0);
    lang = lang_set_find(&own, "text");
    CHECK(lang != NULL && lang->word_chars != NULL &&
          strcmp(lang->word_chars, "'") == 0);

    /* No lookup, no change; a full note area is not overrun. */
    CHECK(lang_apply_config(&own, NULL, NULL, notes, sizeof notes) == 0);
    notes[0] = '\0';
    wrong = lang_apply_config(&own, lookup, NULL, notes, 8);
    CHECK(wrong == 1);
    CHECK(strlen(notes) <= 7);
    lang_set_free(&own);
    configure(NULL, 0);
}


/* The text of a buffer. */
static void
text_is(struct buffer *buffer, const char *expected, const char *where)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(buffer, &length);

    if (bytes == NULL || length != strlen(expected) ||
        memcmp(bytes, expected, length) != 0) {
        printf("FAILED %s\n  got:      \"%.*s\"\n  expected: \"%s\"\n",
               where, conv_uint_to_int(length),
                   bytes != NULL ? bytes : "(null)",
               expected);
        failures++;
    }
    free(bytes);
}


/* The first line which is a rule of make (item C146). */
static void
test_make_rule(void)
{
    static const struct {
        const char *line;
        int is_rule;
    } cases[] = {
        { "x.o: x.c y.h \\", 1 }, { "x.o:", 1 }, { "x.o : x.c", 1 },
        { "build/x.o: src/x.d", 1 }, { "a.o b.d: c.d", 1 },
        { "/tmp/x.o: /usr/include/x.h", 1 }, { "C:\\w\\x.o: a", 1 },
        { "x.o: x.c\r", 1 }, { "x.o:\r", 1 }, { "x.o\t: y", 1 },
        { "", 0 }, { " x.o: x.c", 0 }, { "# x.o: x.c", 0 },
        { "// x.o: x.c", 0 }, { "//x.o: y", 0 }, { "/* a.b: c */", 0 },
        { "/+ a.b: c +/", 0 }, { "module a.b;", 0 },
        { "import std.stdio : writeln;", 0 }, { "import std.stdio :", 0 },
        { "private:", 0 }, { "public:", 0 }, { "x.o: x.c; y", 0 },
        { "x.o x: y", 0 }, { "a.b(c): d", 0 }, { "\"a.b\": c", 0 },
        { "enum a = b : c", 0 }, { ":", 0 }, { "x.o", 0 }, { "x.o:x.c", 0 },
        { "class A.B : C", 0 }, { "'x.o': a", 0 }
    };
    const struct language *d = lang_set_find(&set, "d");
    size_t i;

    CHECK(d != NULL);
    for (i = 0; i < sizeof cases / sizeof cases[0] && d != NULL; i++) {
        if (lang_is_make_rule(d, cases[i].line, strlen(cases[i].line)) !=
            cases[i].is_rule) {
            printf("FAILED make rule \"%s\": wanted %d\n", cases[i].line,
                   cases[i].is_rule);
            failures++;
        }
    }
}


/* D: the extensions, the first line of a file of dependencies, and the
 * interpreters (item C146). */
static void
test_d(void)
{
    const struct language *d = lang_set_find(&set, "d");

    CHECK(d != NULL);
    CHECK(lang_set_find_name(&set, "dlang") == d);
    CHECK(lang_set_find_name(&set, "D") == d);
    configure(NULL, 0);
    expect("x.d", "module x;\n", "d", "extension");
    expect("/src/X.D", "", "d", "extension");
    expect("x.di", "// interface\n", "d", "extension");
    expect("x.d", "import std.stdio : writeln;\n", "d", "extension");
    expect("x.d", "private:\nint x;\n", "d", "extension");
    expect("x.d", "// x.o: y\n", "d", "extension");
    expect("x.d", "#!/usr/bin/env rdmd\nvoid main() {}\n", "d", "extension");

    /* A list of dependencies which gcc -MD wrote is no D. */
    expect("x.d", "x.o: x.c /usr/include/stdio.h \\\n  y.h\n", "", "");
    expect("dir/x.d", "build/x.o: x.c\n", "", "");
    expect("x.d", "x.o x.d: x.c\n", "", "");
    expect("x.d", "x.o:\r\n", "", "");
    expect("x.di", "x.o: y.h\n", "", "");

    /* Only the first line counts, and the other rules are stronger. */
    expect("x.d", "\nx.o: x.c\n", "d", "extension");
    expect("x.d", "module x;\nx.o: x.c\n", "d", "extension");
    expect("x.d", "x.o: x.c\n// vim: ft=d\n", "d", "modeline");
    expect("x.d", "x.o: x.c\n", "", "");
    configure(NULL, 0);
    {
        static const struct pair table[] = {
            { "lang::file::x.d", "d" }
        };

        configure(table, 1);
        expect("x.d", "x.o: x.c\n", "d", "config-name");
        configure(NULL, 0);
    }

    expect("run", "#!/usr/bin/env rdmd\n", "d", "interpreter");
    expect("run", "#!/usr/bin/rdmd\n", "d", "interpreter");
    expect("run", "#!/usr/bin/env dub\n", "d", "interpreter");
    expect("run", "#!/usr/bin/env -S ldc2 -run\n", "d", "interpreter");
    expect("run", "#!/usr/bin/dmd -run\n", "d", "interpreter");
    expect("run", "#!/usr/bin/gdc\n", "d", "interpreter");
}


/* The first line of a Prolog file (item C156). */
static void
test_clause_line(void)
{
    static const struct {
        const char *line;
        int is_clause;
    } cases[] = {
        { ":- module(m, []).", 1 }, { ":- use_module(library(lists)).", 1 },
        { "?- go.", 1 }, { "% a comment", 1 }, { "%% a comment", 1 },
        { "%", 1 }, { "/* a comment */", 1 }, { "foo.", 1 },
        { "foo(a, b).", 1 }, { "foo(X) :- bar(X).", 1 },
        { "foo(X) :-", 1 }, { "foo(X) :- bar(X), baz ; qux.", 1 },
        { "greeting --> [hello].", 1 }, { "s --> a, { x }, b.", 1 },
        { "'Quoted atom' :- x.", 1 }, { "'Quoted' --> x.", 1 },
        { "foo.  \r", 1 },
        { "foo(\"text\").", 0 }, { "foo(a);", 0 },
        { "", 0 }, { "   ", 0 }, { "#!/usr/bin/perl", 0 },
        { "use strict;", 0 }, { "package Foo;", 0 }, { "my $x = 1;", 0 },
        { "%hash = ();", 0 }, { "% $x", 0 }, { "# comment", 0 },
        { "=pod", 0 }, { "print \"hi\\n\";", 0 }, { "program P;", 0 },
        { "{ comment }", 0 }, { "(* comment *)", 0 }, { "unit U;", 0 },
        { "foo(X) :- $y.", 0 }, { "foo(X) :- @y.", 0 }, { "Foo(a).", 0 },
        { " foo.", 0 }, { "1.", 0 }, { "foo { bar }.", 0 }
    };
    const struct language *prolog = lang_set_find(&set, "prolog");
    size_t i;

    CHECK(prolog != NULL);
    for (i = 0; i < sizeof cases / sizeof cases[0] && prolog != NULL; i++) {
        if (lang_is_clause_line(prolog, cases[i].line,
                                strlen(cases[i].line)) != cases[i].is_clause) {
            printf("FAILED clause line \"%s\": wanted %d\n", cases[i].line,
                   cases[i].is_clause);
            failures++;
        }
    }
}


/* The lines which include a header of SystemC (item C159). */
static void
test_systemc_include(void)
{
    static const struct {
        const char *line;
        int is_include;
    } cases[] = {
        { "#include <systemc>", 1 }, { "#include <systemc.h>", 1 },
        { "#include \"systemc.h\"", 1 }, { "# include\t<systemc>", 1 },
        { "  #include <systemc>\r", 1 }, { "#include <sc/systemc>", 1 },
        { "#include <tlm>", 1 }, { "#include <tlm.h>", 1 },
        { "#include <tlm_utils/simple_target_socket.h>", 1 },
        { "#include \"/opt/systemc/include/systemc.h\"", 1 },
        { "", 0 }, { "#include <stdio.h>", 0 }, { "#include <systemc2>", 0 },
        { "#include <systemcx.h>", 0 }, { "#include <asystemc>", 0 },
        { "#include systemc", 0 }, { "#include <systemc", 0 },
        { "#include", 0 }, { "#includes <systemc>", 0 },
        { "// #include <systemc>", 0 }, { "#define systemc", 0 },
        { "include <systemc>", 0 }, { "#include <tlm_utils>", 0 },
        { "#include <tlm_utils/>", 0 }, { "#include <tlmx>", 0 }
    };
    const struct language *systemc = lang_set_find(&set, "systemc");
    size_t i;

    CHECK(systemc != NULL);
    for (i = 0; i < sizeof cases / sizeof cases[0] && systemc != NULL; i++) {
        if (lang_is_listed_include(systemc, cases[i].line,
                                   strlen(cases[i].line)) !=
            cases[i].is_include) {
            printf("FAILED systemc include \"%s\": wanted %d\n",
                   cases[i].line, cases[i].is_include);
            failures++;
        }
    }
}


/* Prolog: the extensions pl, P and pro, which the first line shares out among
 * Perl, Pascal and Prolog, and the interpreters (item C156). */
static void
test_prolog(void)
{
    const struct language *prolog = lang_set_find(&set, "prolog");

    CHECK(prolog != NULL);
    CHECK(lang_set_find_name(&set, "swipl") == prolog);
    CHECK(lang_set_find_name(&set, "Prolog") == prolog);
    configure(NULL, 0);
    expect("x.pro", "", "prolog", "extension");
    expect("x.PRO", "use strict;\n", "prolog", "extension");
    expect("x.pl", ":- use_module(library(lists)).\n", "prolog", "extension");
    expect("x.pl", "% a comment\n", "prolog", "extension");
    expect("x.pl", "foo(a, b).\n", "prolog", "extension");
    expect("x.PL", "go :- write(hi), nl.\n", "prolog", "extension");
    expect("dir/x.pl", "/* c */\n", "prolog", "extension");
    expect("x.pl", "#!/usr/bin/swipl\n", "prolog", "extension");
    expect("x.pl", "#!/usr/bin/env swipl\n:- initialization(main).\n",
           "prolog", "extension");

    /* The other readings of a file of that name stay as they were. */
    expect("x.pl", "", "perl", "extension");
    expect("x.pl", "#!/usr/bin/perl\n", "perl", "extension");
    expect("x.pl", "use strict;\n", "perl", "extension");
    expect("x.pl", "package Foo;\n:- x.\n", "perl", "extension");
    expect("x.pm", ":- x.\n", "perl", "extension");
    expect("x.pl", "#!/usr/bin/env perl\n% x.\n", "perl", "extension");

    /* The extension P is Pascal (p) unless the first line is Prolog. */
    expect("x.P", ":- dynamic a/1.\n", "prolog", "extension");
    expect("x.p", "foo(X) :- bar(X).\n", "prolog", "extension");
    expect("x.P", "program P;\n", "pascal", "extension");
    expect("x.p", "", "pascal", "extension");
    expect("x.dpr", ":- x.\n", "pascal", "extension");

    /* A modeline, the configuration and the interpreter are other rules. */
    expect("x.pl", ":- x.\n% vim: ft=perl\n", "perl", "modeline");
    expect("x.pl", "use strict;\n# vim: ft=prolog\n", "prolog", "modeline");
    expect("run", "#!/usr/bin/swipl\n", "prolog", "interpreter");
    expect("run", "#!/usr/bin/env gprolog\n", "prolog", "interpreter");
    expect("run", "#!/usr/bin/yap -q\n", "prolog", "interpreter");
    {
        static const struct pair table[] = {
            { "lang::ext::pl", "perl" }, { "lang::file::go.pl", "prolog" }
        };

        configure(table, 2);
        expect("x.pl", ":- x.\n", "perl", "config-extension");
        expect("go.pl", "use strict;\n", "prolog", "config-name");
        configure(NULL, 0);
    }
}



/* Lisp: the extensions, the names, the file names and the interpreters (item
 * C157).  Emacs Lisp (el) is another dialect and is not Lisp here. */
static void
test_lisp(void)
{
    const struct language *lisp = lang_set_find(&set, "lisp");

    CHECK(lisp != NULL);
    CHECK(lang_set_find_name(&set, "common-lisp") == lisp);
    CHECK(lang_set_find_name(&set, "Lisp") == lisp);
    CHECK(lang_set_find_name(&set, "cl") == lisp);
    configure(NULL, 0);
    expect("x.lisp", "(defun f ())\n", "lisp", "extension");
    expect("/src/X.LISP", "", "lisp", "extension");
    expect("x.lsp", ";; x\n", "lisp", "extension");
    expect("x.cl", "(in-package :x)\n", "lisp", "extension");
    expect("x.asd", "(defsystem x)\n", "lisp", "extension");
    expect(".sbclrc", "", "lisp", "filename");
    expect("x.el", "(defun f ())\n", "", "");
    expect("x.txt", ";;; -*- mode: lisp -*-\n", "lisp", "modeline");
    expect("x.txt", ";; -*- Common-Lisp -*-\n", "lisp", "modeline");
    expect("run", "#!/usr/bin/sbcl --script\n", "lisp", "interpreter");
    expect("run", "#!/usr/bin/env sbcl\n", "lisp", "interpreter");
    expect("run", "#!/usr/bin/env -S clisp -q\n", "lisp", "interpreter");
    expect("run", "#!/usr/bin/ecl\n", "lisp", "interpreter");
    expect("run", "#!/usr/bin/guile\n", "", "");
}



/* PL/I: the extensions and the other names (item C161). */
static void
test_pl1(void)
{
    const struct language *pl1 = lang_set_find(&set, "pl1");

    CHECK(pl1 != NULL);
    CHECK(lang_set_find_name(&set, "pli") == pl1);
    CHECK(lang_set_find_name(&set, "PL1") == pl1);
    configure(NULL, 0);
    expect("x.pl1", "x = 1;\n", "pl1", "extension");
    expect("/src/X.PLI", "", "pl1", "extension");
    expect("x.plx", "/* c */\n", "pl1", "extension");
    expect("x.pl", "x = 1;\n", "perl", "extension");
    expect("x.pl1", "x.o: x.c\n", "pl1", "extension");
    expect("x.pl", "/* vim: ft=pli */\n", "pl1", "modeline");
}



/* SystemC: the files of C++ which include its header (item C159). */
static void
test_systemc(void)
{
    const struct language *sc = lang_set_find(&set, "systemc");
    const struct language *c = lang_set_find(&set, "c");
    struct buffer *buffer;
    char text[8192];
    size_t i;

    CHECK(sc != NULL && c != NULL);
    CHECK(lang_set_find_name(&set, "SystemC") == sc);
    CHECK(lang_set_find_name(&set, "sc") == sc);
    configure(NULL, 0);
    expect("x.cpp", "#include <systemc>\n", "systemc", "extension");
    expect("x.h", "// a\n#include <systemc.h>\n", "systemc", "extension");
    expect("/s/X.CC", "#include \"systemc.h\"\n", "systemc", "extension");
    expect("x.hpp", "#include <tlm>\n", "systemc", "extension");
    expect("x.cxx", "#include <tlm_utils/a.h>\n", "systemc", "extension");
    expect("x.cpp", "#include <stdio.h>\nint x;\n", "c", "extension");
    expect("x.cpp", "", "c", "extension");
    expect("x.c", "#include <systemc.h>\n", "c", "extension");
    expect("x.d", "#include <systemc.h>\n", "d", "extension");
    expect("x.py", "#include <systemc.h>\n", "python", "extension");

    /* Only the first hundred lines count. */
    text[0] = '\0';
    for (i = 0; i < 99; i++) {
        strcat(text, "int x;\n");
    }
    strcat(text, "#include <systemc>\n");
    expect("x.cpp", text, "systemc", "extension");
    strcpy(text, "");
    for (i = 0; i < 100; i++) {
        strcat(text, "int x;\n");
    }
    strcat(text, "#include <systemc>\n");
    expect("x.cpp", text, "c", "extension");

    /* The other rules are stronger than the text, and the name alone (no
     * buffer) says C. */
    expect("x.cpp", "#include <systemc>\n// vim: ft=c\n", "c", "modeline");
    expect("x.cpp", "int x;\n// lmsb: language=systemc\n", "systemc",
           "modeline");
    {
        static const struct pair table[] = {
            { "lang::file::x.cpp", "c" }, { "lang::ext::hh", "c" }
        };

        configure(table, 2);
        expect("x.cpp", "#include <systemc>\n", "c", "config-name");
        expect("a.hh", "#include <systemc>\n", "c", "config-extension");
        expect("a.cc", "#include <systemc>\n", "systemc", "extension");
        configure(NULL, 0);
    }
    buffer = make_buffer("#include <systemc>\n");
    CHECK(lang_registry_detect(&set, "x.cpp", NULL, NULL, NULL, NULL) == c);
    CHECK(lang_registry_for_file(&set, "x.cpp", buffer) == sc);
    CHECK(lang_registry_for_file(&set, "x.cpp", NULL) == c);
    CHECK(lang_registry_passed_over(sc, buffer) == 0);
    CHECK(lang_registry_passed_over(sc, NULL) == 0);
    CHECK(lang_registry_passed_over(c, buffer) == 0);
    buffer_free(buffer);
    buffer = make_buffer("int x;\n");
    CHECK(lang_registry_for_file(&set, "x.cpp", buffer) == c);
    CHECK(lang_registry_passed_over(sc, buffer) != 0);
    CHECK(lang_registry_for_file(&set, "x.zzz", buffer) == NULL);
    buffer_free(buffer);
}



/* Algol 68: the names, the extensions and the interpreters (item C160). */
static void
test_algol68(void)
{
    const struct language *a68 = lang_set_find(&set, "algol68");

    CHECK(a68 != NULL);
    CHECK(lang_set_find_name(&set, "algol-68") == a68);
    CHECK(lang_set_find_name(&set, "Algol") == a68);
    CHECK(lang_set_find_name(&set, "a68g") == a68);
    configure(NULL, 0);
    expect("x.a68", "BEGIN\nEND\n", "algol68", "extension");
    expect("/src/X.A68", "", "algol68", "extension");
    expect("x.alg", "# c #\n", "algol68", "extension");
    expect("x.a68", "#!/usr/bin/env a68g\nprint(1)\n", "algol68",
           "extension");
    expect("x.a68", "# vim: ft=python #\n", "python", "modeline");
    expect("x.txt", "# -*- mode: algol68 -*- #\n", "algol68", "modeline");
    expect("x.txt", "# lmsb: language=a68g #\n", "algol68", "modeline");
    expect("run", "#!/usr/bin/env a68g\nprint(1)\n", "algol68",
           "interpreter");
    expect("run", "#!/usr/bin/a68g\n", "algol68", "interpreter");
    expect("run", "#!/usr/bin/env -S algol68g --quiet\n", "algol68",
           "interpreter");
    expect("run", "#!/usr/bin/a68g --quiet\n", "algol68", "interpreter");
}


/* Forth: the extensions, the first line of an F# file and the interpreters
 * (item C158). */
static void
test_forth(void)
{
    const struct language *forth = lang_set_find(&set, "forth");

    CHECK(forth != NULL);
    CHECK(lang_set_find_name(&set, "gforth") == forth);
    CHECK(lang_set_find_name(&set, "Forth") == forth);
    configure(NULL, 0);
    expect("x.fs", "\\ a comment\n: f ;\n", "forth", "extension");
    expect("x.FTH", ": f ;\n", "forth", "extension");
    expect("/src/x.4th", "", "forth", "extension");
    expect("x.forth", "variable x\n", "forth", "extension");
    expect("x.fs", "( stack comment )\n", "forth", "extension");
    expect("x.fs", "#! /usr/bin/env gforth\n: f ;\n", "forth", "extension");

    /* The first line of an F# file under the name of a Forth file. */
    expect("x.fs", "module Main\nlet x = 1\n", "", "");
    expect("x.fs", "open System\n", "", "");
    expect("dir/x.fs", "// a comment\nlet x = 1\n", "", "");
    expect("x.fth", "// a comment\n", "", "");
    expect("x.fs", "\nmodule Main\n", "forth", "extension");
    expect("x.fs", ": f ;\nmodule Main\n", "forth", "extension");
    expect("x.fs", "module Main\n\\ vim: ft=forth\n", "forth", "modeline");
    {
        static const struct pair table[] = {
            { "lang::file::x.fs", "forth" }
        };

        configure(table, 1);
        expect("x.fs", "module Main\n", "forth", "config-name");
        configure(NULL, 0);
    }

    expect("run", "#!/usr/bin/env gforth\n", "forth", "interpreter");
    expect("run", "#!/usr/bin/gforth-fast\n", "forth", "interpreter");
    expect("run", "#! /usr/bin/pfe\n", "forth", "interpreter");
    expect("run", "#!/usr/bin/env -S swiftforth -x\n", "forth",
           "interpreter");
}


static void
test_trim(void)
{
    const struct language *c = lang_set_find(&set, "c");
    const struct language *python = lang_set_find(&set, "python");
    const struct language *text = lang_set_find(&set, "text");
    struct buffer *buffer;

    CHECK(c != NULL && python != NULL && text != NULL);
    buffer = make_buffer("int x;  \n\t\nint y;\t \nz;\n  ");
    CHECK(lang_trim_trailing(c, buffer) == 4);
    text_is(buffer, "int x;\n\nint y;\nz;\n", "trim in C");
    CHECK(lang_trim_trailing(c, buffer) == 0);
    text_is(buffer, "int x;\n\nint y;\nz;\n", "trim twice");
    buffer_free(buffer);

    /* A line which ends inside a string keeps its blanks. */
    buffer = make_buffer("a = \"\"\"doc  \nmore \n\"\"\"  \nb = 1  \n");
    CHECK(lang_trim_trailing(python, buffer) == 2);
    text_is(buffer, "a = \"\"\"doc  \nmore \n\"\"\"\nb = 1\n",
            "trim in a docstring");
    buffer_free(buffer);

    /* A block comment is text which may be trimmed. */
    buffer = make_buffer("/* a  \n b */  \n");
    CHECK(lang_trim_trailing(c, buffer) == 2);
    text_is(buffer, "/* a\n b */\n", "trim in a block comment");
    buffer_free(buffer);

    /* Line ends stay as they are, and an empty buffer is fine. */
    buffer = make_buffer("a \r\nb  \r\n");
    CHECK(lang_trim_trailing(text, buffer) == 2);
    text_is(buffer, "a\r\nb\r\n", "trim keeps CR LF");
    buffer_free(buffer);
    buffer = make_buffer("");
    CHECK(lang_trim_trailing(text, buffer) == 0);
    buffer_free(buffer);
}


/* A list of tab columns in tabs is taken and reported (C138). */
static void
test_tab_list(void)
{
    struct language *lang = parse("language x\ntab-columns 7 10\n");
    char value[256];
    char error[160];

    if (lang == NULL) {
        return;
    }
    CHECK(lang_param_get(lang, "tabs", value, sizeof value) != 0);
    CHECK_TEXT(value, "7 10");
    CHECK(lang_param_get(lang, "indent-width", value, sizeof value) != 0);
    CHECK_TEXT(value, "3");
    CHECK(lang_param_set(lang, "tabs", "5 9 13", error, sizeof error) == 0);
    CHECK(lang_next_tab_stop(lang, 0) == 4);
    CHECK(lang_next_tab_stop(lang, 4) == 8);
    CHECK(lang_next_tab_stop(lang, 12) == 16);
    CHECK(lang_param_get(lang, "tabs", value, sizeof value) != 0);
    CHECK_TEXT(value, "5 9 13");
    CHECK(lang_param_get(lang, "indent-width", value, sizeof value) != 0);
    CHECK_TEXT(value, "4");

    /* A list which is not good leaves the columns as they are. */
    CHECK(lang_param_set(lang, "tabs", "5 5", error, sizeof error) != 0);
    CHECK_TEXT(error, "tabs must be from 1 to 32 or rising columns from 1 to "
               "1000, not \"5 5\"");
    CHECK(lang_param_set(lang, "tabs", "5 x", error, sizeof error) != 0);
    CHECK(lang_param_set(lang, "tabs", "5 2000", error, sizeof error) != 0);
    CHECK(lang_param_get(lang, "tabs", value, sizeof value) != 0);
    CHECK_TEXT(value, "5 9 13");

    /* One number is an interval again. */
    CHECK(lang_param_set(lang, "tabs", "3", error, sizeof error) == 0);
    CHECK(lang_param_get(lang, "tabs", value, sizeof value) != 0);
    CHECK_TEXT(value, "3");
    lang_free(lang);
}


int
main(void)
{
    lang_set_init(&set);
    lang_set_scan(&set, LMSB_MACROS_SOURCE "/lang");
    CHECK(set.count >= 20);
    test_globs();
    test_names();
    test_files();
    test_interpreters();
    test_make_rule();
    test_d();
    test_clause_line();
    test_prolog();
    test_lisp();
    test_pl1();
    test_systemc_include();
    test_systemc();
    test_algol68();
    test_forth();
    test_modelines();
    test_configuration();
    test_conflicts();
    test_parse();
    test_no_jp4nt();
    test_parameters();
    test_brace_and_colors();
    test_apply_config();
    test_trim();
    test_tab_list();
    lang_set_free(&set);
    if (failures != 0) {
        printf("test_langreg: %d failures\n", failures);

        return 1;
    }
    printf("test_langreg: all checks passed\n");

    return 0;
}
