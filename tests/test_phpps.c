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
 * Unit test of PHP and PowerShell with realistic files (tests/samples, items
 * C99 and C100): indenting every line of a file, as it is and with the
 * indent taken away, gives the file; some of its lines have the expected
 * colors; the list of routines is right.  No display is needed.
 */

#include "check.h"
#include "buffer.h"
#include "conv.h"
#include "lang.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define MAX_SAMPLE 65536
#define MAX_ROLES 256

struct colors {
    const char *line;       /* The text of a line of the sample. */
    const char *roles;      /* The letters of LANG_ROLE_LETTERS. */
};

static const struct colors php_colors[] = {
    { "use function array_map as map;",
      "kkk.kkkkkkkk...........kk....." },
    { "    public function &list(): array",
      "....kkkkkk.kkkkkkkk..........kkkkk" },
    { "        $label = \"Total of {$this->owner} for $currency: ${sum}\";",
      ".................ssssssssss..............sssss.........ss......s." },
    { "Dear customer {$this->owner},",
      "ssssssssssssss..............s" },
    { "        <!-- A list of the items, if any. -->",
      "........ccccccccccccccccccccccccccccccccccccc" },
    { "                    <li data-id=\"<?= $item->id ?>\">",
      "................................sppp...........pps." },
    { "            <p>It's broken, if you ask for it.</p>",
      ".................................................." },
    { "        <footer>&copy; <? echo $year ?></footer>",
      ".......................pp.kkkk.......pp........." },
};

static const struct colors powershell_colors[] = {
    { "    Url   = \"http://host/page#top\"",
      "............ssssssssssssssssssssss" },
    { "    Tag   = a#b",
      "..............." },
    { "    Range = -10..10",
      ".............nn..nn" },
    { "        return \"$($this.Name): $($this.Count)\"",
      "........kkkkkk.s.............ss..............s" },
    { "            { $_ -gt 100 } { Write-Warning \"$($file.Name) is huge\" }",
      ".................kkk.nnn...................s.............sssssssss.." },
};


static struct buffer *
load(const char *name)
{
    static char text[MAX_SAMPLE];
    char path[4096];
    struct buffer *buffer = buffer_new();
    FILE *stream;
    size_t length = 0;

    snprintf(path, sizeof path, "%s/../tests/samples/%s", LMSB_MACROS_SOURCE,
             name);
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        length = fread(text, 1, sizeof text, stream);
        fclose(stream);
    }
    CHECK(length > 0 && length < sizeof text);
    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, text, length) == 0);

    return buffer;
}


/* Indent every line from the top; a line which changes is reported. */
static void
reindent(struct lang_an *an, struct buffer *buffer,
         const struct language *lang, const struct buffer *wanted)
{
    size_t line;

    for (line = 0; line < buffer_line_count(buffer); line++) {
        size_t length = 0;
        size_t wanted_length = 0;
        const char *text = buffer_line_text(buffer, line, &length);
        const char *good;

        lang_an_bind(an, lang, buffer);
        if (length > 0) {
            CHECK(lang_set_line_indent(buffer, lang, line,
                                       lang_calc_indent(an, line)) == 0);
        }
        text = buffer_line_text(buffer, line, &length);
        good = buffer_line_text(wanted, line, &wanted_length);
        if (length != wanted_length ||
            (length > 0 && memcmp(text, good, length) != 0)) {
            printf("FAILED %s line %zu: \"%.*s\"\n", lang->name, line + 1,
                   conv_int(conv_i64(length)), text);
            failures++;

            return;
        }
    }
}


/* Take away the indent of the lines which the indent may change: those
 * which do not start in a string or a comment. */
static void
unindent(struct lang_an *an, struct buffer *buffer,
         const struct language *lang)
{
    size_t line;

    for (line = 0; line < buffer_line_count(buffer); line++) {
        struct lang_state state;

        lang_an_bind(an, lang, buffer);
        state = lang_an_state(an, line);
        if (state.mode == LANG_MODE_NORMAL &&
            state.outer_mode == LANG_MODE_NORMAL) {
            CHECK(lang_set_line_indent(buffer, lang, line, 0) == 0);
        }
    }
}


static void
check_colors(struct lang_an *an, struct buffer *buffer,
             const struct language *lang, const struct colors *colors,
             size_t count)
{
    size_t i;

    lang_an_bind(an, lang, buffer);
    for (i = 0; i < count; i++) {
        size_t line;
        int found = 0;

        for (line = 0; line < buffer_line_count(buffer) && found == 0;
             line++) {
            size_t length = 0;
            const char *text = buffer_line_text(buffer, line, &length);
            const unsigned char *roles = NULL;
            char got[MAX_ROLES];
            size_t k;

            if (length != strlen(colors[i].line) || length >= sizeof got ||
                memcmp(text, colors[i].line, length) != 0) {
                continue;
            }
            found = 1;
            CHECK(lang_an_roles(an, line, &roles) == length);
            for (k = 0; k < length && roles != NULL; k++) {
                got[k] = LANG_ROLE_LETTERS[roles[k]];
            }
            got[k] = '\0';
            CHECK_TEXT(got, colors[i].roles);
        }
        CHECK(found != 0);
    }
}


static void
check_sample(const struct lang_set *set, const char *language,
             const char *file, const struct colors *colors, size_t count,
             const char *routines)
{
    const struct language *lang = lang_set_find(set, language);
    struct buffer *buffer = load(file);
    struct buffer *wanted = load(file);
    struct lang_routine *list = NULL;
    struct lang_an an;
    char names[512];
    size_t found = 0;
    size_t used = 0;
    size_t i;

    CHECK(lang != NULL);
    if (lang == NULL) {
        return;
    }
    lang_apply_tabs(lang, buffer);
    lang_apply_tabs(lang, wanted);
    lang_an_init(&an);
    check_colors(&an, buffer, lang, colors, count);
    reindent(&an, buffer, lang, wanted);
    unindent(&an, buffer, lang);
    reindent(&an, buffer, lang, wanted);
    lang_an_bind(&an, lang, buffer);
    CHECK(lang_routines(&an, &list, &found) == 0);
    names[0] = '\0';
    for (i = 0; i < found && used < sizeof names; i++) {
        int n = snprintf(names + used, sizeof names - used, "%s%s",
                         i > 0 ? " " : "", list[i].name);

        used += n > 0 ? strlen(names + used) : 0;
    }
    CHECK_TEXT(names, routines);
    free(list);
    lang_an_free(&an);
    buffer_free(buffer);
    buffer_free(wanted);
}


int
main(void)
{
    struct lang_set set;

    lang_set_init(&set);
    lang_set_scan(&set, LMSB_MACROS_SOURCE "/lang");
    CHECK(set.errors[0] == '\0');
    check_sample(&set, "php", "web.php", php_colors,
                 sizeof php_colors / sizeof php_colors[0],
                 "__construct list count total");
    check_sample(&set, "powershell", "admin.ps1", powershell_colors,
                 sizeof powershell_colors / sizeof powershell_colors[0],
                 "Get-LargeFile");
    lang_set_free(&set);
    if (failures == 0) {
        printf("test_phpps: all checks passed\n");
    }

    return failures == 0 ? 0 : 1;
}
