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
 * Unit test of the classes of the configuration editor (item C179).  For
 * every language of the registry the classes which the data gives
 * (lang_classes, the value of language_setting "classes") are compared with
 * the roles which the scanner gives to the example of the language (the
 * directive sample): the example must show every class and no other one.  A
 * language without highlight (text) has no classes, and an example with no
 * role.  No display and no editor are needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "lang.h"

#include <stdio.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif


/* The classes which the scanner gives to the lines of the example. */
static unsigned
sample_classes(const struct language *lang)
{
    struct lang_state state;
    unsigned found = 0;
    size_t k;

    memset(&state, 0, sizeof state);
    for (k = 0; k < lang->sample_count; k++) {
        char text[LANG_SAMPLE_WIDTH * 2];
        unsigned char roles[LANG_SAMPLE_WIDTH * 2];
        const char *line = lang->sample[k];
        size_t used = 0;
        size_t i;

        while (*line == '>') {
            memcpy(text + used, "    ", 4);
            used += 4;
            line++;
        }
        snprintf(text + used, sizeof text - used, "%s", line);
        memset(roles, 0, sizeof roles);
        lang_scan_line(lang, &state, text, strlen(text), roles);
        for (i = 0; i < strlen(text); i++) {
            switch (roles[i]) {
            case LANG_COMMENT:
                found |= 1u << LANG_CLASS_COMMENT;
                break;
            case LANG_STRING:
                found |= 1u << LANG_CLASS_STRING;
                break;
            case LANG_CHARACTER:
                found |= 1u << LANG_CLASS_CHARACTER;
                break;
            case LANG_KEYWORD:
                found |= 1u << LANG_CLASS_KEYWORD;
                break;
            case LANG_NUMBER:
                found |= 1u << LANG_CLASS_NUMBER;
                break;
            case LANG_PREPROCESSOR:
                found |= 1u << LANG_CLASS_PREPROCESSOR;
                break;
            default:
                break;
            }
        }
    }

    return found;
}


/* With the argument "--list" print a line for each language, for the window
 * script scripts/xlangall: its name, the words of its classes and "braces"
 * when it has brace styles, separated by "|". */
static void
list_languages(const struct lang_set *set)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];
        unsigned classes = lang_classes(lang);
        size_t c;

        printf("%s|", lang->name);
        for (c = 0; c < LANG_CLASS_COUNT; c++) {
            if ((classes & (1u << c)) != 0) {
                printf("%s ", lang_class_names[c]);
            }
        }
        printf("|%s\n", lang->brace_styles != 0 ? "braces" : "");
    }
}


int
main(int argc, char **argv)
{
    struct lang_set set;
    size_t i;
    int plain = 0;

    lang_set_init(&set);
    lang_set_scan(&set, LMSB_MACROS_SOURCE "/lang");
    if (argc > 1 && strcmp(argv[1], "--list") == 0) {
        list_languages(&set);
        lang_set_free(&set);

        return 0;
    }
    CHECK(set.count >= 40);
    CHECK_TEXT(set.errors, "");
    for (i = 0; i < set.count; i++) {
        const struct language *lang = set.items[i];
        unsigned classes = lang_classes(lang);
        unsigned found = sample_classes(lang);

        if (classes != found) {
            printf("language %s: classes %02x, example shows %02x\n",
                   lang->name, classes, found);
        }
        CHECK(classes == found);
        CHECK(lang->sample_count > 0);
        if (strcmp(lang->name, LANG_PLAIN_NAME) == 0) {
            plain = 1;
            CHECK(classes == 0);
        } else {
            CHECK(classes != 0);
        }
    }
    CHECK(plain != 0);
    lang_set_free(&set);
    if (failures != 0) {
        return 1;
    }
    printf("test_langclasses: all checks passed\n");

    return 0;
}
