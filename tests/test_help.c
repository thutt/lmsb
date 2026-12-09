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
 * Unit test of the data of the help system (src/help.[ch]): the reading of
 * help files and the problems it reports, the merge of topics, the lookup by
 * name, alias and command, the filter of the index (against a model), the
 * page of a topic, the links of a line, the history, and the help files of
 * the program (macros/help and the file which scripts/mkhelp.py makes): the
 * lines are short, every link and every "see also" leads to a topic, and
 * every topic has a title.  No display is needed.  Nothing depends on the
 * clock.  Files are made in a directory which mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "help.h"
#include "test_tmp.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static const char *const sample =
    "# A comment.\n"
    "%topic Alpha Topic\n"
    "%title The first one\n"
    "%group Letters\n"
    "%alias first\n"
    "%alias The   Alpha\n"
    "%command alpha\n"
    "%command alpha 2\n"
    "%see Beta\n"
    "%see Missing Topic\n"
    "\n"
    "First line of alpha.\n"
    "\\% A line which starts with a percent.\n"
    "\\# A line which starts with a number sign.\n"
    "\\x stays.\n"
    "\n"
    "\n"
    "%topic beta\n"
    "%title The second\n"
    "Text of beta, see [[Alpha Topic]] and [[nothing]].\n"
    "%topic ALPHA   topic\n"
    "%title Not taken\n"
    "%group Not this\n"
    "More of alpha.\n"
    "\n"
    "\n";


static void
load_ok(struct help *help, const char *text)
{
    char error[300];

    CHECK(help_load(help, "t.hlp", text, strlen(text), error,
                    sizeof error) == 0);
    if (failures > 0) {
        printf("  %s\n", error);
    }
}


static int
load_fails(const char *text, const char *message)
{
    struct help help;
    char error[300];
    int bad;

    help_init(&help);
    bad = help_load(&help, "t.hlp", text, strlen(text), error,
                    sizeof error);
    if (bad == 0 || strcmp(error, message) != 0) {
        printf("  wanted \"%s\", got \"%s\"\n", message,
               bad == 0 ? "no problem" : error);
        help_free(&help);

        return 0;
    }
    help_free(&help);

    return 1;
}


static void
test_read(void)
{
    struct help help;
    const struct help_topic *topic;
    size_t number;
    char *page;

    help_init(&help);
    load_ok(&help, sample);
    help_finish(&help);
    CHECK(help_count(&help) == 2);

    /* The topics are in the order of their names. */
    topic = help_topic(&help, 0);
    CHECK(topic != NULL && strcmp(topic->name, "Alpha Topic") == 0);
    CHECK(topic != NULL && strcmp(topic->key, "alpha topic") == 0);
    CHECK(topic != NULL && strcmp(topic->title, "The first one") == 0);
    CHECK(topic != NULL && strcmp(topic->group, "Letters") == 0);
    CHECK(topic != NULL && topic->see_count == 2);
    topic = help_topic(&help, 1);
    CHECK(topic != NULL && strcmp(topic->name, "beta") == 0);
    CHECK(help_topic(&help, 2) == NULL);

    /* A second topic of the same name adds to the text, after a blank line;
     * blank lines at the ends go, and the escapes are taken away. */
    topic = help_topic(&help, 0);
    CHECK(topic != NULL &&
          strcmp(topic->text,
                 "First line of alpha.\n"
                 "% A line which starts with a percent.\n"
                 "# A line which starts with a number sign.\n"
                 "\\x stays.\n"
                 "\n"
                 "More of alpha.\n") == 0);
    CHECK(topic != NULL && topic->text_length == strlen(topic->text));

    /* The page. */
    page = help_page(&help, 0);
    CHECK(page != NULL);
    if (page != NULL) {
        CHECK_TEXT(page,
                   "Alpha Topic\n"
                   "===========\n"
                   "The first one\n"
                   "Group: Letters\n"
                   "\n"
                   "First line of alpha.\n"
                   "% A line which starts with a percent.\n"
                   "# A line which starts with a number sign.\n"
                   "\\x stays.\n"
                   "\n"
                   "More of alpha.\n"
                   "\n"
                   "See also: [[beta]]  [[Missing Topic]]\n");
        free(page);
    }
    page = help_page(&help, 1);
    CHECK(page != NULL);
    if (page != NULL) {
        CHECK_TEXT(page,
                   "beta\n"
                   "====\n"
                   "The second\n"
                   "\n"
                   "Text of beta, see [[Alpha Topic]] and [[nothing]].\n"
                   "\n");
        free(page);
    }
    CHECK(help_page(&help, 2) == NULL);

    /* A group which is a topic is a link. */
    help_free(&help);
    help_init(&help);
    load_ok(&help, "%topic a\n%group B\nx\n%topic b\n");
    help_finish(&help);
    page = help_page(&help, 0);
    CHECK(page != NULL && strstr(page, "Group: [[b]]\n") != NULL);
    free(page);
    page = help_page(&help, 1);
    CHECK(page != NULL && strcmp(page, "b\n=\n\n") == 0);
    free(page);
    CHECK(help_find(&help, "a", &number) == 0 && number == 0);
    help_free(&help);
}


/* The list of related topics wraps before the 80th column, and goes on
 * under the first name. */
static void
test_see_wrap(void)
{
    struct help help;
    char text[3000];
    size_t used = 0;
    char *page;
    char *line;
    int lines_with_links = 0;
    size_t i;

    used += conv_size(snprintf(text + used, sizeof text - used,
                              "%%topic Hub\nbody\n"));
    for (i = 0; i < 12; i++) {
        used += conv_size(snprintf(text + used, sizeof text - used,
                                  "%%see Related topic number %zu\n", i));
    }
    help_init(&help);
    load_ok(&help, text);
    help_finish(&help);
    page = help_page(&help, 0);
    CHECK(page != NULL);
    for (line = page; page != NULL && *line != '\0';) {
        size_t length = strcspn(line, "\n");

        CHECK(length <= HELP_LINE_MAX);
        if (strstr(line, "[[") != NULL && strstr(line, "[[") < line + length) {
            lines_with_links++;
        }
        line += length;
        if (*line == '\n') {
            line++;
        }
    }
    CHECK(lines_with_links == 6);
    CHECK(page != NULL &&
          strstr(page, "See also: [[Related topic number 0]]  [[Related "
                 "topic number 1]]\n"
                 "          [[Related topic number 2]]  [[Related topic "
                 "number 3]]\n") != NULL);
    free(page);
    help_free(&help);
}


static void
test_problems(void)
{
    char longline[200];

    CHECK(load_fails("text\n", "t.hlp:1: text comes before the first "
                     "%topic"));
    CHECK(load_fails("%title x\n", "t.hlp:1: a directive comes before the "
                     "first %topic"));
    CHECK(load_fails("%topic a\n%nothing x\n",
                     "t.hlp:2: this directive is not known"));
    CHECK(load_fails("%topic\n", "t.hlp:1: a topic name has 1 to 80 "
                     "bytes"));
    CHECK(load_fails("%topic a [[b]]\n", "t.hlp:1: a topic name has no "
                     "double brackets"));
    CHECK(load_fails("%topic a\n%title\n",
                     "t.hlp:2: the directive has no text"));
    CHECK(load_fails("%topic a\n\tx\n", "t.hlp:2: the line has a tab"));
    CHECK(load_fails("%topic a\nx\xc3\xa9\n", "t.hlp:2: the line has a "
                     "character which is not printable ASCII"));
    CHECK(load_fails("%topic a\nx\r\n", "t.hlp:2: the line has a "
                     "character which is not printable ASCII"));
    memset(longline, 'x', 81);
    longline[81] = '\0';
    {
        char text[300];

        snprintf(text, sizeof text, "%%topic a\n%s\n", longline);
        CHECK(load_fails(text, "t.hlp:2: the line is longer than 80 "
                         "columns"));
        snprintf(text, sizeof text, "%%topic a\n%s\n", longline + 1);
        {
            struct help help;
            char error[300];

            help_init(&help);
            CHECK(help_load(&help, "t.hlp", text, strlen(text), error,
                            sizeof error) == 0);
            help_free(&help);
        }
    }
}


static void
test_lookup(void)
{
    struct help help;
    size_t number;
    const char *command;

    help_init(&help);
    load_ok(&help, sample);
    help_finish(&help);
    CHECK(help_find(&help, "alpha topic", &number) == 0 && number == 0);
    CHECK(help_find(&help, "  ALPHA    Topic ", &number) == 0 &&
          number == 0);
    CHECK(help_find(&help, "first", &number) == 0 && number == 0);
    CHECK(help_find(&help, "the alpha", &number) == 0 && number == 0);
    CHECK(help_find(&help, "Beta", &number) == 0 && number == 1);
    CHECK(help_find(&help, "alpha", &number) != 0);
    CHECK(help_find(&help, "", &number) != 0);
    CHECK(help_find(&help, "   ", &number) != 0);
    CHECK(help_for_command(&help, "alpha", &number) == 0 && number == 0);
    CHECK(help_for_command(&help, "alpha 2", &number) == 0 && number == 0);
    CHECK(help_for_command(&help, "alpha 3", &number) == 0 && number == 0);
    CHECK(help_for_command(&help, "  alpha  ", &number) == 0 &&
          number == 0);
    CHECK(help_for_command(&help, "beta", &number) != 0);
    CHECK(help_for_command(&help, "", &number) != 0);
    CHECK(help_for_command(&help, "alp", &number) != 0);
    CHECK(help_command_of(&help, 0, 0, &command) == 0);
    CHECK(strcmp(command, "alpha") == 0);
    CHECK(help_command_of(&help, 0, 1, &command) == 0);
    CHECK(strcmp(command, "alpha 2") == 0);
    CHECK(help_command_of(&help, 0, 2, &command) != 0);
    CHECK(help_command_of(&help, 1, 0, &command) != 0);

    /* A second load adds, and the numbers are those of the new order. */
    load_ok(&help, "%topic 0 first\n%command zero\n");
    help_finish(&help);
    CHECK(help_count(&help) == 3);
    CHECK(help_find(&help, "0 first", &number) == 0 && number == 0);
    CHECK(help_find(&help, "alpha topic", &number) == 0 && number == 1);
    CHECK(help_for_command(&help, "alpha", &number) == 0 && number == 1);
    CHECK(help_for_command(&help, "zero", &number) == 0 && number == 0);
    help_clear(&help);
    CHECK(help_count(&help) == 0);
    help_free(&help);
}


static void
test_fold(void)
{
    char out[16];

    CHECK(help_fold("  Hello \t WORLD  ", out, sizeof out) == 11);
    CHECK_TEXT(out, "hello world");
    CHECK(help_fold("", out, sizeof out) == 0);
    CHECK(help_fold("   ", out, sizeof out) == 0);
    CHECK(help_fold("ABCDEFGHIJKLMNOPQRS", out, sizeof out) == 15);
    CHECK_TEXT(out, "abcdefghijklmno");
    CHECK(help_fold("abc def", out, 5) == 4);
    CHECK_TEXT(out, "abc ");
    CHECK(help_fold("x", out, 0) == 0);
}


/* ---- The filter, against a model ---- */

#define MODEL_TOPICS 60

static unsigned long seed = 12345;


/* The letter in lower case. */
static char
to_lower_char(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return conv_char(c + 'a' - 'A');
    }

    return c;
}

static unsigned long
next_random(unsigned long limit)
{
    seed = seed * 1103515245UL + 12345UL;

    return (seed >> 16) % limit;
}


static const char *const vocabulary[] = {
    "alpha", "Beta", "gamma", "delta", "Key", "buffer", "window", "mark",
    "SEARCH", "file", "write", "undo"
};

#define WORDS (sizeof vocabulary / sizeof vocabulary[0])

struct model_topic {
    char name[80];
    char title[80];
    char alias[80];
};

static struct model_topic model[MODEL_TOPICS];


static void
make_phrase(char *out, size_t size, unsigned long words)
{
    unsigned long i;

    out[0] = '\0';
    for (i = 0; i < words; i++) {
        size_t used = strlen(out);

        snprintf(out + used, size - used, "%s%s", i > 0 ? " " : "",
                 vocabulary[next_random(WORDS)]);
    }
}


/* The model of the filter: written from the rules of the header, with plain
 * loops and a rank for each topic.  Returns the count; the numbers are in
 * the order of (rank, number). */
static size_t
model_filter(const char *query, size_t *numbers)
{
    char words[8][80];
    size_t word_count = 0;
    size_t count = 0;
    size_t rank;
    size_t n;
    size_t at = 0;
    char whole[200];

    whole[0] = '\0';
    while (query[at] != '\0') {
        size_t length = 0;
        char lowered[80];

        while (query[at] == ' ') {
            at++;
        }
        while (query[at] != '\0' && query[at] != ' ') {
            char c = query[at];

            lowered[length] = to_lower_char(c);
            length++;
            at++;
        }
        lowered[length] = '\0';
        if (length > 0) {
            snprintf(words[word_count], sizeof words[0], "%s", lowered);
            if (word_count > 0) {
                strcat(whole, " ");
            }
            strcat(whole, lowered);
            word_count++;
        }
    }
    for (rank = 0; rank < 4; rank++) {
        for (n = 0; n < MODEL_TOPICS; n++) {
            char name[80];
            char hay[300];
            size_t k;
            size_t w;
            int all = 1;
            size_t my_rank;

            for (k = 0; k <= strlen(model[n].name); k++) {
                char c = model[n].name[k];

                name[k] = to_lower_char(c);
            }
            snprintf(hay, sizeof hay, "%s\n%s\n%s", name, model[n].title,
                     model[n].alias);
            for (k = 0; hay[k] != '\0'; k++) {
                hay[k] = to_lower_char(hay[k]);
            }
            for (w = 0; w < word_count; w++) {
                if (strstr(hay, words[w]) == NULL) {
                    all = 0;
                }
            }
            if (all == 0) {
                continue;
            }
            my_rank = 3;
            if (word_count == 0) {
                my_rank = 2;
            } else if (strcmp(name, whole) == 0) {
                my_rank = 0;
            } else if (strncmp(name, whole, strlen(whole)) == 0) {
                my_rank = 1;
            } else if (strstr(name, whole) != NULL) {
                my_rank = 2;
            }
            if (my_rank == rank) {
                numbers[count] = n;
                count++;
            }
        }
    }

    return count;
}


/* The topics of the model are loaded in the order of their names, so that
 * the number of a topic is its place in the model. */
static void
test_filter_model(void)
{
    struct help help;
    char text[20000];
    size_t used = 0;
    size_t i;
    size_t n;
    int round;

    /* Names which are different and sorted: a number and then words. */
    for (n = 0; n < MODEL_TOPICS; n++) {
        char phrase[40];

        make_phrase(phrase, sizeof phrase, 1 + next_random(2));
        snprintf(model[n].name, sizeof model[n].name, "%02zu %s", n, phrase);
        make_phrase(model[n].title, sizeof model[n].title,
                    next_random(4));
        make_phrase(model[n].alias, sizeof model[n].alias,
                    next_random(3));
        used += conv_size(snprintf(text + used, sizeof text - used,
                                  "%%topic %s\n%%title %s\n", model[n].name,
                                  model[n].title));
        if (model[n].title[0] == '\0') {
            used -= strlen("%title \n");
            text[used] = '\0';
        }
        if (model[n].alias[0] != '\0') {
            used += conv_size(snprintf(text + used, sizeof text - used,
                                      "%%alias %s\n", model[n].alias));
        }
        used += conv_size(snprintf(text + used, sizeof text - used, "x\n"));
    }
    help_init(&help);
    load_ok(&help, text);
    help_finish(&help);
    CHECK(help_count(&help) == MODEL_TOPICS);
    for (round = 0; round < 600; round++) {
        char query[100];
        size_t got[MODEL_TOPICS];
        size_t want[MODEL_TOPICS];
        size_t got_count;
        size_t want_count;
        unsigned long kind = next_random(5);

        if (kind == 0) {
            query[0] = '\0';
        } else if (kind == 1) {
            snprintf(query, sizeof query, "%02lu", next_random(MODEL_TOPICS));
        } else if (kind == 2) {
            const char *word = vocabulary[next_random(WORDS)];

            snprintf(query, sizeof query, "%.*s",
                     conv_uint_to_int(1 + next_random(
                         strlen(word))), word);
        } else {
            make_phrase(query, sizeof query, 1 + next_random(3));
        }
        want_count = model_filter(query, want);
        got_count = help_filter(&help, query, got, MODEL_TOPICS);
        CHECK(got_count == want_count);
        for (i = 0; i < got_count && i < want_count; i++) {
            if (got[i] != want[i]) {
                printf("  query \"%s\": place %zu is %zu, wanted %zu\n",
                       query, i, got[i], want[i]);
                CHECK(got[i] == want[i]);
                break;
            }
        }
    }

    /* The size limit cuts the numbers, not the count. */
    {
        size_t few[3];

        CHECK(help_filter(&help, "", few, 3) == MODEL_TOPICS);
        CHECK(few[0] == 0 && few[1] == 1 && few[2] == 2);
        CHECK(help_filter(&help, "", few, 0) == MODEL_TOPICS);
    }
    help_free(&help);
}


static void
test_filter_ranks(void)
{
    struct help help;
    size_t numbers[8];
    size_t count;

    help_init(&help);
    load_ok(&help,
            "%topic copy\nx\n"
            "%topic copy_file\nx\n"
            "%topic file copy\nx\n"
            "%topic other\n%title a copy of the thing\nx\n"
            "%topic zebra\n%alias copy me\nx\n");
    help_finish(&help);
    count = help_filter(&help, "COPY", numbers, 8);
    CHECK(count == 5);
    CHECK(numbers[0] == 0);
    CHECK(numbers[1] == 1);
    CHECK(numbers[2] == 2);
    CHECK(numbers[3] == 3);
    CHECK(numbers[4] == 4);
    CHECK(help_filter(&help, "copy file", numbers, 8) == 2);
    CHECK(help_filter(&help, "file copy", numbers, 8) == 2);
    CHECK(numbers[0] == 2);
    CHECK(help_filter(&help, "nothing", numbers, 8) == 0);
    CHECK(help_filter(&help, "  ", numbers, 8) == 5);
    help_free(&help);
}


static void
test_links(void)
{
    const char *line = "See [[one]] and [[two words]], not [[a] or [[]].";
    size_t start = 99;
    char name[40];

    CHECK(help_link_at(line, 4, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK_TEXT(name, "one");
    CHECK(help_link_at(line, 10, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK(help_link_at(line, 11, &start, name, sizeof name) != 0);
    CHECK(help_link_at(line, 3, &start, name, sizeof name) != 0);
    CHECK(help_link_at(line, 16, &start, name, sizeof name) == 0);
    CHECK(start == 16);
    CHECK_TEXT(name, "two words");
    CHECK(help_link_at(line, 28, &start, name, sizeof name) == 0);
    CHECK(start == 16);
    CHECK(help_link_at(line, 29, &start, name, sizeof name) != 0);
    CHECK(help_link_at(line, 40, &start, name, sizeof name) != 0);

    CHECK(help_link_next(line, 0, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK(help_link_next(line, 4, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK(help_link_next(line, 5, &start, name, sizeof name) == 0);
    CHECK(start == 16);
    CHECK_TEXT(name, "two words");
    CHECK(help_link_next(line, 17, &start, name, sizeof name) != 0);

    CHECK(help_link_prev(line, 4, &start, name, sizeof name) != 0);
    CHECK(help_link_prev(line, 5, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK(help_link_prev(line, 16, &start, name, sizeof name) == 0);
    CHECK(start == 4);
    CHECK(help_link_prev(line, 17, &start, name, sizeof name) == 0);
    CHECK(start == 16);
    CHECK(help_link_prev(line, 1000, &start, name, sizeof name) == 0);
    CHECK(start == 16);
    CHECK(help_link_prev("none here", 5, &start, name, sizeof name) != 0);
    CHECK(help_link_at("", 0, &start, name, sizeof name) != 0);
    CHECK(help_link_next("[[x]]", 0, &start, name, sizeof name) == 0);
    CHECK(start == 0);
    CHECK_TEXT(name, "x");

    /* A short buffer cuts the name. */
    CHECK(help_link_at("[[abcdef]]", 0, &start, name, 4) == 0);
    CHECK_TEXT(name, "abc");

    /* A link has no brackets inside and 1 to 80 bytes. */
    CHECK(help_link_at("[[a[b]]", 0, &start, name, sizeof name) != 0);
    CHECK(help_link_at("[[[a]]", 0, &start, name, sizeof name) != 0);
    CHECK(help_link_at("[[[a]]", 1, &start, name, sizeof name) == 0);
    CHECK(start == 1);
    CHECK(help_link_at("[[]]", 0, &start, name, sizeof name) != 0);
    {
        char text[200];

        memset(text, 'x', sizeof text);
        text[0] = '[';
        text[1] = '[';
        text[2 + 81] = ']';
        text[3 + 81] = ']';
        text[4 + 81] = '\0';
        CHECK(help_link_at(text, 0, &start, name, sizeof name) != 0);
        text[2 + 80] = ']';
        text[3 + 80] = ']';
        text[4 + 80] = '\0';
        CHECK(help_link_at(text, 0, &start, name, sizeof name) == 0);
    }
}


static void
test_history(void)
{
    struct help help;
    size_t number = 99;

    help_init(&help);
    CHECK(help_history_count(&help) == 0);
    CHECK(help_back(&help, &number) != 0);
    CHECK(help_forward(&help, &number) != 0);
    CHECK(help_history_get(&help, 0, &number) != 0);
    help_visit(&help, 5);
    help_visit(&help, 5);
    CHECK(help_history_count(&help) == 1);
    help_finish(&help);
    CHECK(help_history_count(&help) == 0);
    help_visit(&help, 5);
    CHECK(help_back(&help, &number) != 0);
    help_visit(&help, 7);
    help_visit(&help, 9);
    CHECK(help_history_count(&help) == 3);
    CHECK(help_history_place(&help) == 2);
    CHECK(help_back(&help, &number) == 0 && number == 7);
    CHECK(help_back(&help, &number) == 0 && number == 5);
    CHECK(help_back(&help, &number) != 0);
    CHECK(help_history_place(&help) == 0);
    CHECK(help_forward(&help, &number) == 0 && number == 7);
    help_visit(&help, 7);
    CHECK(help_history_count(&help) == 3);
    help_visit(&help, 1);
    CHECK(help_history_count(&help) == 3);
    CHECK(help_history_get(&help, 2, &number) == 0 && number == 1);
    CHECK(help_history_get(&help, 1, &number) == 0 && number == 7);
    CHECK(help_history_get(&help, 0, &number) == 0 && number == 5);
    CHECK(help_history_get(&help, 3, &number) != 0);
    CHECK(help_forward(&help, &number) != 0);
    {
        size_t i;

        for (i = 0; i < 100; i++) {
            help_visit(&help, 100 + i);
        }
        CHECK(help_history_count(&help) == 103);
        CHECK(help_back(&help, &number) == 0 && number == 198);
    }
    help_free(&help);
}


/* ---- The files of the program ---- */

static char *
read_all(const char *path)
{
    FILE *file = fopen(path, "rb");
    char *data;
    size_t size = 0;
    size_t got;

    if (file == NULL) {
        return NULL;
    }
    data = malloc(1 << 22);
    if (data == NULL) {
        fclose(file);

        return NULL;
    }
    while ((got = fread(data + size, 1, (1 << 22) - 1 - size, file)) > 0) {
        size += got;
    }
    fclose(file);
    data[size] = '\0';

    return data;
}


static void
load_file(struct help *help, const char *path, const char *label)
{
    char *text = read_all(path);
    char error[300];

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    if (help_load(help, label, text, strlen(text), error,
                  sizeof error) != 0) {
        printf("  %s\n", error);
        CHECK(0);
    }
    free(text);
}


/* Every link of every topic, and every name of "see", is a topic. */
static void
check_links(const struct help *help)
{
    size_t i;

    for (i = 0; i < help_count(help); i++) {
        const struct help_topic *topic = help_topic(help, i);
        const char *at = topic->text;
        size_t k;

        CHECK(topic->title[0] != '\0');
        for (k = 0; k < topic->see_count; k++) {
            size_t number;

            if (help_find(help, topic->see[k], &number) != 0) {
                printf("  topic %s: see %s is no topic\n", topic->name,
                       topic->see[k]);
                CHECK(0);
            }
        }
        if (topic->group[0] != '\0') {
            size_t number;

            if (help_find(help, topic->group, &number) != 0) {
                printf("  topic %s: group %s is no topic\n", topic->name,
                       topic->group);
                CHECK(0);
            }
        }
        while (*at != '\0') {
            size_t length = strcspn(at, "\n");
            char line[200];
            size_t column = 0;
            size_t start;
            char name[100];

            snprintf(line, sizeof line, "%.*s", conv_uint_to_int(length), at);
            CHECK(length <= HELP_LINE_MAX);
            while (help_link_next(line, column, &start, name,
                                  sizeof name) == 0) {
                size_t number;

                if (help_find(help, name, &number) != 0) {
                    printf("  topic %s: the link %s is no topic\n",
                           topic->name, name);
                    CHECK(0);
                }
                column = start + 1;
            }
            at += length;
            if (*at == '\n') {
                at++;
            }
        }
    }
}


static void
test_shipped(void)
{
    char macros[PATH_MAX];
    char tree[PATH_MAX];
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 8];
    struct help help;
    char *manifest;
    size_t length;
    size_t at = 0;
    size_t number;
    int status;

    snprintf(macros, sizeof macros, "%s", LMSB_MACROS_SOURCE);
    length = strlen(macros);
    CHECK(length > 7 && strcmp(macros + length - 7, "/macros") == 0);
    snprintf(tree, sizeof tree, "%.*s", conv_uint_to_int(length - 7), macros);
    CHECK(tmp_make_root("help") == 0);
    snprintf(path, sizeof path, "%s/generated.hlp", root);
    snprintf(command, sizeof command,
             "python3 -I -B '%s/scripts/mkhelp.py' '%s/docs/MACRO-REFERENCE"
             ".txt' '%s/docs/PROGRAM-REFERENCE.txt' '%s/keytables/default"
             ".help' '%s'", tree, tree, tree, macros, path);
    status = system(command);
    CHECK(status == 0);
    snprintf(command, sizeof command,
             "python3 -I -B %s/scripts/docgen/mktext.py %s/docs/manual "
             "%s", tree, tree, root);
    status = system(command);
    CHECK(status == 0);

    snprintf(path, sizeof path, "%s/help/files.txt", macros);
    manifest = read_all(path);
    CHECK(manifest != NULL);
    help_init(&help);
    while (manifest != NULL && manifest[at] != '\0') {
        size_t end = strcspn(manifest + at, "\n");
        char name[100];

        if (end > 0 && manifest[at] != '#') {
            snprintf(name, sizeof name, "%.*s", conv_uint_to_int(end),
                     manifest + at);
            if (name[0] == '?') {
                snprintf(path, sizeof path, "%s/%s", root, name + 1);
            } else {
                snprintf(path, sizeof path, "%s/help/%s", macros, name);
            }
            load_file(&help, path, name);
        }
        at += end;
        if (manifest[at] == '\n') {
            at++;
        }
    }
    free(manifest);
    help_finish(&help);
    CHECK(help_count(&help) > 500);
    check_links(&help);

    /* The topics which the rest of the program counts on. */
    CHECK(help_find(&help, "Help", &number) == 0);
    CHECK(help_find(&help, "help::context", &number) == 0);
    CHECK(help_find(&help, "strlen", &number) == 0);
    CHECK(help_find(&help, "font::size", &number) == 0);
    CHECK(help_find(&help, "Language files", &number) == 0);

    /* The manuals in the text form (item C173). */
    CHECK(help_find(&help, "Manuals", &number) == 0);
    CHECK(help_find(&help, "Manual index", &number) == 0);
    CHECK(help_find(&help, "Manual: The language Forth", &number) == 0);
    CHECK(help_find(&help, "manual lang-forth", &number) == 0);
    CHECK(help_find(&help, "manual prog-keys", &number) == 0);
    CHECK(help_find(&help, "manual mac-help", &number) == 0);
    CHECK(help_find(&help, "Index: forth language", &number) == 0);
    CHECK(help_for_command(&help, "write_buffer", &number) == 0);
    CHECK(help_for_command(&help, "mark 3", &number) == 0);
    CHECK(help_for_command(&help, "help::key_lookup", &number) == 0);
    help_free(&help);
    tmp_remove_tree(root);
}


int
main(void)
{
    test_read();
    test_see_wrap();
    test_problems();
    test_lookup();
    test_fold();
    test_filter_model();
    test_filter_ranks();
    test_links();
    test_history();
    test_shipped();
    if (failures != 0) {
        printf("test_help: %d checks failed\n", failures);

        return 1;
    }
    printf("test_help: all checks passed\n");

    return 0;
}
