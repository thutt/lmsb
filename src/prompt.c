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

#define _POSIX_C_SOURCE 200809L

#include "prompt.h"

#include "buffer.h"
#include "colors.h"
#include "conv.h"
#include "mouse.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>



void
prompt_start(struct prompt_line *line, const char *initial)
{
    size_t length;

    if (initial == NULL) {
        initial = "";
    }
    length = strlen(initial);
    if (length >= PROMPT_MAX) {
        length = PROMPT_MAX - 1;
    }
    memcpy(line->text, initial, length);
    line->text[length] = '\0';
    line->length = length;
    line->cursor = length;
}


void
prompt_line_place(struct prompt_line *line, int column)
{
    size_t at = 0;

    if (column > 0) {
        at = buffer_fit_columns(line->text, line->length, conv_size(column),
                                NULL);
    }
    line->cursor = at;
}


/* Whether the text is one printable character, as a key makes it. */
static int
is_printable(const char *text)
{
    unsigned int first = text[0] & 0xff;

    return first > ' ' && first != 0x7f;
}


/* The offset of the character before the offset. */
static size_t
before(const struct prompt_line *line, size_t offset)
{
    while (offset > 0) {
        offset--;
        if ((line->text[offset] & 0xc0) != 0x80) {
            break;
        }
    }

    return offset;
}


/* A letter, a digit, an underscore, or part of a character of several bytes
 * belongs to a word. */
static int
is_word_byte(char byte)
{
    unsigned int value = byte & 0xff;

    return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'z') ||
           (value >= 'A' && value <= 'Z') || value == '_' || value >= 0x80;
}


/* Remove the bytes from "from" up to "to". */
static void
cut(struct prompt_line *line, size_t from, size_t to)
{
    memmove(line->text + from, line->text + to, line->length - to + 1);
    line->length -= to - from;
    if (line->cursor > to) {
        line->cursor -= to - from;
    } else if (line->cursor > from) {
        line->cursor = from;
    }
}


/* Put the text in at the cursor if it fits. */
static void
insert(struct prompt_line *line, const char *text)
{
    size_t size = strlen(text);

    if (line->length + size < PROMPT_MAX) {
        memmove(line->text + line->cursor + size, line->text + line->cursor,
                line->length - line->cursor + 1);
        memcpy(line->text + line->cursor, text, size);
        line->length += size;
        line->cursor += size;
    }
}


/* The name of a key of the keypad is the name of the plain key with a
 * prefix. */
static const char *
plain_name(const char *name)
{
    if (strncmp(name, "Keypad-", 7) == 0) {
        return name + 7;
    }

    return name;
}


enum prompt_state
prompt_key(struct prompt_line *line, const char *name, const char *text)
{
    const char *plain = plain_name(name);

    if (strcmp(name, "Enter") == 0 || strcmp(name, "Keypad-Enter") == 0) {
        return PROMPT_DONE;
    }
    if (strcmp(name, "Esc") == 0 || strcmp(name, "Ctrl-g") == 0 ||
        strcmp(name, "Ctrl-G") == 0) {
        return PROMPT_CANCELLED;
    }
    if (strcmp(plain, "Backspace") == 0) {
        if (line->cursor > 0) {
            cut(line, before(line, line->cursor), line->cursor);
        }

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Del") == 0) {
        if (line->cursor < line->length) {
            size_t size = buffer_char_length(line->text, line->length,
                                             line->cursor);

            cut(line, line->cursor, line->cursor + size);
        }

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Left") == 0) {
        line->cursor = before(line, line->cursor);

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Right") == 0) {
        if (line->cursor < line->length) {
            line->cursor += buffer_char_length(line->text, line->length,
                                               line->cursor);
        }

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Home") == 0) {
        line->cursor = 0;

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "End") == 0) {
        line->cursor = line->length;

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Ctrl-Left") == 0 ||
        strcmp(name, "Ctrl-Keypad-Left") == 0) {
        while (line->cursor > 0 &&
               is_word_byte(line->text[line->cursor - 1]) == 0) {
            line->cursor--;
        }
        while (line->cursor > 0 &&
               is_word_byte(line->text[line->cursor - 1]) != 0) {
            line->cursor--;
        }

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Ctrl-Right") == 0 ||
        strcmp(name, "Ctrl-Keypad-Right") == 0) {
        while (line->cursor < line->length &&
               is_word_byte(line->text[line->cursor]) != 0) {
            line->cursor++;
        }
        while (line->cursor < line->length &&
               is_word_byte(line->text[line->cursor]) == 0) {
            line->cursor++;
        }

        return PROMPT_EDITING;
    }
    if (strcmp(name, "Ctrl-u") == 0 || strcmp(name, "Ctrl-U") == 0) {
        cut(line, 0, line->cursor);

        return PROMPT_EDITING;
    }
    if (strcmp(name, "space") == 0) {
        text = " ";
    } else if (strncmp(name, "Ctrl-", 5) == 0 ||
               strncmp(name, "Alt-", 4) == 0 || is_printable(text) == 0) {
        return PROMPT_EDITING;
    }
    insert(line, text);

    return PROMPT_EDITING;
}


enum prompt_state
prompt_keys(struct prompt_line *line, const char *keys)
{
    size_t length = strlen(keys);
    size_t at = 0;

    while (at < length) {
        char text[8];
        size_t size = buffer_char_length(keys, length, at);
        enum prompt_state state;

        memcpy(text, keys + at, size);
        text[size] = '\0';
        at += size;
        if (text[0] == '\n') {
            state = prompt_key(line, "Enter", "\r");
        } else if (text[0] == '\b') {
            state = prompt_key(line, "Backspace", "\b");
        } else if (text[0] == '\033') {
            state = prompt_key(line, "Esc", "\033");
        } else if (text[0] == ' ') {
            state = prompt_key(line, "space", " ");
        } else {
            state = prompt_key(line, text, text);
        }
        if (state != PROMPT_EDITING) {
            return state;
        }
    }

    return PROMPT_EDITING;
}


int
prompt_choice(const char *choices, const char *name, const char *text)
{
    char letter;

    if (strcmp(name, "Esc") == 0 || strcmp(name, "Ctrl-g") == 0 ||
        strcmp(name, "Ctrl-G") == 0) {
        return 0;
    }
    if (strncmp(name, "Ctrl-", 5) == 0 || strncmp(name, "Alt-", 4) == 0 ||
        text[0] == '\0' || text[1] != '\0') {
        return -1;
    }
    letter = text[0];
    if (letter >= 'A' && letter <= 'Z') {
        letter = "abcdefghijklmnopqrstuvwxyz"[letter - 'A'];
    }
    if (letter != '\0' && strchr(choices, letter) != NULL) {
        return letter;
    }

    return -1;
}


/* The history. */

void
history_init(struct history *history, size_t limit)
{
    memset(history, 0, sizeof *history);
    history->limit = limit > 0 ? limit : 1;
}


void
history_free(struct history *history)
{
    size_t i;
    size_t j;

    for (i = 0; i < history->count; i++) {
        for (j = 0; j < history->lists[i].count; j++) {
            free(history->lists[i].entries[j]);
        }
        free(history->lists[i].entries);
    }
    history->count = 0;
}


/* The list of the kind, or NULL if there is none.  With "create" a list is
 * made if need be (NULL when there is no room). */
static struct history_list *
find_list(struct history *history, const char *kind, int create)
{
    size_t i;

    for (i = 0; i < history->count; i++) {
        if (strncmp(history->lists[i].name, kind, HISTORY_NAME - 1) == 0) {
            return &history->lists[i];
        }
    }
    if (create == 0 || history->count >= HISTORY_KINDS) {
        return NULL;
    }
    memset(&history->lists[history->count], 0, sizeof history->lists[0]);
    snprintf(history->lists[history->count].name, HISTORY_NAME, "%s", kind);
    history->count++;

    return &history->lists[history->count - 1];
}


int
history_add(struct history *history, const char *kind, const char *text)
{
    struct history_list *list;
    char *copy;
    char **entries;
    size_t i;

    if (text[0] == '\0') {
        return 0;
    }
    list = find_list(history, kind, 1);
    if (list == NULL) {
        return 1;
    }
    for (i = 0; i < list->count; i++) {
        if (strcmp(list->entries[i], text) == 0) {
            char *same = list->entries[i];

            memmove(list->entries + i, list->entries + i + 1,
                    (list->count - i - 1) * sizeof *list->entries);
            list->entries[list->count - 1] = same;

            return 0;
        }
    }
    copy = malloc(strlen(text) + 1);
    if (copy == NULL) {
        return 1;
    }
    strcpy(copy, text);
    if (list->count >= history->limit) {
        free(list->entries[0]);
        memmove(list->entries, list->entries + 1,
                (list->count - 1) * sizeof *list->entries);
        list->entries[list->count - 1] = copy;

        return 0;
    }
    entries = realloc(list->entries, (list->count + 1) * sizeof *entries);
    if (entries == NULL) {
        free(copy);

        return 1;
    }
    list->entries = entries;
    list->entries[list->count] = copy;
    list->count++;

    return 0;
}


size_t
history_count(const struct history *history, const char *kind)
{
    size_t i;

    for (i = 0; i < history->count; i++) {
        if (strncmp(history->lists[i].name, kind, HISTORY_NAME - 1) == 0) {
            return history->lists[i].count;
        }
    }

    return 0;
}


const char *
history_entry(const struct history *history, const char *kind, size_t index)
{
    size_t i;

    for (i = 0; i < history->count; i++) {
        if (strncmp(history->lists[i].name, kind, HISTORY_NAME - 1) == 0) {
            if (index < history->lists[i].count) {
                return history->lists[i].entries[index];
            }

            return NULL;
        }
    }

    return NULL;
}


size_t
history_kind_count(const struct history *history)
{
    return history->count;
}


const char *
history_kind_name(const struct history *history, size_t index)
{
    if (index >= history->count) {
        return NULL;
    }

    return history->lists[index].name;
}


/* A session. */

static const struct prompt_services *default_services;


void
prompt_set_default_services(const struct prompt_services *services)
{
    default_services = services;
}


const struct prompt_services *
prompt_default_services(void)
{
    return default_services;
}


void
prompt_session_start(struct prompt_session *session, const char *initial,
                     const struct prompt_services *services, const char *kind,
                     enum prompt_completion completion,
                     char *const *names, size_t name_count)
{
    memset(session, 0, sizeof *session);
    prompt_start(&session->line, initial);
    session->services = services;
    snprintf(session->kind, sizeof session->kind, "%s", kind);
    session->completion = completion;
    session->names = names;
    session->name_count = name_count;
}


void
prompt_session_free(struct prompt_session *session)
{
    completion_free(&session->choices);
    completion_free(&session->lines);
    free(session->ranked);
    session->ranked = NULL;
}


void
prompt_session_default_text(struct prompt_session *session)
{
    session->fresh = 1;
}


void
prompt_session_select_all(struct prompt_session *session)
{
    session->select_all = session->line.length > 0 ? 1 : 0;
}


/* Find the buffers which match the line, and put the selection on the first.
 * Without memory nothing matches. */
static void
live_update(struct prompt_session *session)
{
    session->selected = 0;
    session->moved = 0;
    session->matches = 0;
    if (session->ranked != NULL && session->services != NULL &&
        session->services->buffer_rank != NULL &&
        session->services->buffer_rank(session->services->context,
                                       session->line.text, session->buffers,
                                       session->buffer_count, session->ranked,
                                       &session->matches) != 0) {
        session->matches = 0;
    }
}


int
prompt_session_buffers(struct prompt_session *session,
                       const struct complete_buffer *buffers, size_t count)
{
    free(session->ranked);
    session->ranked = malloc((count + 1) * sizeof *session->ranked);
    session->completion = PROMPT_COMPLETE_BUFFERS;
    session->buffers = buffers;
    session->buffer_count = count;
    live_update(session);

    return session->ranked == NULL;
}


void
prompt_live_label(const struct complete_buffer *buffer, char *out,
                  size_t size)
{
    if (buffer->path != NULL && buffer->path[0] != '\0') {
        snprintf(out, size, "%s   %s", buffer->name, buffer->path);
    } else {
        snprintf(out, size, "%s", buffer->name);
    }
}


/* Ask the services for the lines of the history, once for each session. */
static void
load_history(struct prompt_session *session)
{
    if (session->loaded != 0) {
        return;
    }
    session->loaded = 1;
    if (session->services != NULL && session->services->history_load != NULL &&
        session->services->history_load(session->services->context,
                                        session->kind,
                                        &session->lines) != 0) {
        completion_free(&session->lines);
    }
}


/* Walk the history: older (direction one) or newer (zero). */
static void
walk_history(struct prompt_session *session, int older)
{
    size_t count;

    load_history(session);
    count = session->lines.count;
    if (older != 0) {
        if (count == 0) {
            return;
        }
        if (session->walking == 0) {
            snprintf(session->typed, sizeof session->typed, "%s",
                     session->line.text);
            session->walking = 1;
            session->walk = 0;
        } else if (session->walk + 1 < count) {
            session->walk++;
        }
        prompt_start(&session->line,
                     session->lines.items[count - 1 - session->walk]);

        return;
    }
    if (session->walking == 0) {
        return;
    }
    if (session->walk == 0) {
        session->walking = 0;
        prompt_start(&session->line, session->typed);

        return;
    }
    session->walk--;
    prompt_start(&session->line,
                 session->lines.items[count - 1 - session->walk]);
}


/* Replace the text before the cursor. */
static void
replace_word(struct prompt_session *session, const char *text)
{
    struct prompt_line *line = &session->line;
    size_t size = strlen(text);
    size_t tail = line->length - line->cursor;

    if (size + tail >= PROMPT_MAX) {
        return;
    }
    memmove(line->text + size, line->text + line->cursor, tail + 1);
    memcpy(line->text, text, size);
    line->length = size + tail;
    line->cursor = size;
}


void
prompt_session_choose(struct prompt_session *session, const char *choice)
{
    replace_word(session, choice);
    session->tabbed = 0;
    if (session->completion == PROMPT_COMPLETE_BUFFERS) {
        live_update(session);
        session->moved = 1;
    }
}


/* Tab in a buffer prompt. */
static void
complete_buffer_name(struct prompt_session *session)
{
    char text[PROMPT_MAX];
    size_t i;

    text[0] = '\0';
    if (session->matches == 0 || session->services == NULL ||
        session->services->buffer_text == NULL ||
        session->services->buffer_text(session->services->context,
                                       session->line.text, session->buffers,
                                       session->buffer_count, session->ranked,
                                       session->matches, text,
                                       sizeof text) != 0) {
        session->tabbed = 0;

        return;
    }
    if (session->tabbed == 0 && text[0] != '\0') {
        replace_word(session, text);
        live_update(session);
        session->tabbed = session->matches > 1 ? 1 : 0;

        return;
    }
    if (session->matches < 2) {
        session->tabbed = 0;

        return;
    }
    completion_free(&session->choices);
    for (i = 0; i < session->matches; i++) {
        if (completion_add(&session->choices,
                           session->buffers[session->ranked[i]].name,
                           "") != 0) {
            completion_free(&session->choices);

            return;
        }
    }
    session->want_menu = 1;
    session->tabbed = 0;
}


static void
complete(struct prompt_session *session)
{
    struct completion found;
    char word[PROMPT_MAX];
    size_t common;
    int rc;

    if (session->completion == PROMPT_COMPLETE_NONE) {
        session->tabbed = 0;

        return;
    }
    if (session->completion == PROMPT_COMPLETE_BUFFERS) {
        complete_buffer_name(session);

        return;
    }
    memcpy(word, session->line.text, session->line.cursor);
    word[session->line.cursor] = '\0';
    found.items = NULL;
    found.count = 0;
    found.fold = 0;
    if (session->services == NULL || session->services->complete == NULL) {
        rc = 0;
    } else if (session->completion == PROMPT_COMPLETE_NAMES &&
               strchr(word, ' ') != NULL) {
        rc = 0;
    } else {
        rc = session->services->complete(session->services->context,
                                         session->completion, word,
                                         session->ignore_case,
                                         session->names, session->name_count,
                                         &found);
    }
    if (rc != 0 || found.count == 0) {
        session->tabbed = 0;
        if (rc == 0) {
            completion_free(&found);
        }

        return;
    }
    common = completion_common(&found);
    if (found.count > 1 && (session->tabbed != 0 ||
                            common <= strlen(word))) {
        completion_free(&session->choices);
        session->choices = found;
        session->want_menu = 1;
        session->tabbed = 0;

        return;
    }
    if (common > strlen(word)) {
        char text[PROMPT_MAX];

        if (common < sizeof text) {
            memcpy(text, found.items[0], common);
            text[common] = '\0';
            replace_word(session, text);
        }
    }
    session->tabbed = found.count > 1 ? 1 : 0;
    completion_free(&found);
}


/* Whether the key replaces a default text: it makes a slash, a tilde or a
 * dollar sign, with no modifier. */
static int
starts_whole_name(const char *name, const char *text)
{
    return strncmp(name, "Ctrl-", 5) != 0 && strncmp(name, "Alt-", 4) != 0 &&
           (text[0] == '/' || text[0] == '~' || text[0] == '$') &&
           text[1] == '\0';
}


/* Whether the key makes a character: it has no Ctrl or Alt, and its text is
 * not empty and not a control character (the bytes of a UTF-8 character are
 * negative as a char). */
static int
types_character(const char *name, const char *text)
{
    return strncmp(name, "Ctrl-", 5) != 0 && strncmp(name, "Alt-", 4) != 0 &&
           text[0] != '\0' && (text[0] < 0 || text[0] >= ' ') &&
           text[0] != 0x7f;
}


/* Move the selection of the live list. */
static void
move_selection(struct prompt_session *session, int down)
{
    if (session->matches == 0) {
        return;
    }
    if (down != 0) {
        if (session->selected + 1 < session->matches) {
            session->selected++;
        }
    } else if (session->selected > 0) {
        session->selected--;
    }
    session->moved = 1;
}


enum prompt_state
prompt_session_key(struct prompt_session *session, const char *name,
                   const char *text)
{
    const char *plain = plain_name(name);
    char before_text[PROMPT_MAX];
    enum prompt_state state;

    completion_free(&session->choices);
    session->want_menu = 0;
    if (session->select_all != 0) {
        session->select_all = 0;
        if (types_character(name, text) != 0) {
            prompt_start(&session->line, "");
        } else if (strcmp(plain, "Backspace") == 0 ||
                   strcmp(plain, "Del") == 0) {
            prompt_start(&session->line, "");

            return PROMPT_EDITING;
        }
    }
    if (session->fresh != 0) {
        session->fresh = 0;
        if (starts_whole_name(name, text) != 0) {
            prompt_start(&session->line, "");
        }
    }
    if (session->completion == PROMPT_COMPLETE_BUFFERS &&
        (strcmp(plain, "Up") == 0 || strcmp(plain, "Down") == 0)) {
        move_selection(session, strcmp(plain, "Down") == 0);
        session->tabbed = 0;

        return PROMPT_EDITING;
    }
    if (strcmp(plain, "Up") == 0 || strcmp(plain, "Down") == 0) {
        walk_history(session, strcmp(plain, "Up") == 0);
        session->tabbed = 0;

        return PROMPT_EDITING;
    }
    if (strcmp(name, "Tab") == 0 || strcmp(name, "Complete-Again") == 0) {
        complete(session);

        return PROMPT_EDITING;
    }
    session->tabbed = 0;
    if (session->completion == PROMPT_COMPLETE_BUFFERS &&
        session->matches > 0 &&
        (strcmp(name, "Enter") == 0 || strcmp(name, "Keypad-Enter") == 0) &&
        (session->line.length > 0 || session->moved != 0)) {
        prompt_start(&session->line,
                     session->buffers[session->ranked[session->selected]].name);
    }
    memcpy(before_text, session->line.text, sizeof before_text);
    state = prompt_key(&session->line, name, text);
    if (state == PROMPT_DONE &&
        (session->completion == PROMPT_COMPLETE_FILES ||
         session->completion == PROMPT_COMPLETE_DIRS)) {
        char expanded[PROMPT_MAX];

        if (complete_expand(session->line.text, expanded,
                            sizeof expanded) == 0) {
            prompt_start(&session->line, expanded);
        }
    }
    if (state == PROMPT_DONE && session->services != NULL &&
        session->services->history_add != NULL) {
        session->services->history_add(session->services->context,
                                       session->kind, session->line.text);
    }
    if (state == PROMPT_EDITING &&
        strcmp(before_text, session->line.text) != 0) {
        session->walking = 0;
        if (session->completion == PROMPT_COMPLETE_BUFFERS) {
            live_update(session);
        }
    }

    return state;
}


enum prompt_state
prompt_session_keys(struct prompt_session *session, const char *keys)
{
    size_t length = strlen(keys);
    size_t at = 0;

    while (at < length) {
        char text[8];
        size_t size = buffer_char_length(keys, length, at);
        enum prompt_state state;

        memcpy(text, keys + at, size);
        text[size] = '\0';
        at += size;
        if (text[0] == '\n') {
            state = prompt_session_key(session, "Enter", "\r");
        } else if (text[0] == '\b') {
            state = prompt_session_key(session, "Backspace", "\b");
        } else if (text[0] == '\033') {
            state = prompt_session_key(session, "Esc", "\033");
        } else if (text[0] == '\t') {
            state = prompt_session_key(session, "Tab", "\t");
        } else if (text[0] == ' ') {
            state = prompt_session_key(session, "space", " ");
        } else {
            state = prompt_session_key(session, text, text);
        }
        if (state != PROMPT_EDITING) {
            return state;
        }
    }

    return PROMPT_EDITING;
}


/* The message line. */

void
message_line_set(struct message_line *line, int is_error, const char *text)
{
    snprintf(line->text, sizeof line->text, "%s", text);
    line->is_error = is_error;
}


int
message_line_key(struct message_line *line)
{
    int had = line->text[0] != '\0';

    line->text[0] = '\0';
    line->is_error = 0;

    return had;
}


void
message_line_draw(const struct message_line *line, struct screen *screen,
                  int row, uint8_t role)
{
    screen_fill(screen, 0, row, screen->columns, 1, ' ', role);
    if (line->text[0] == '\0') {
        return;
    }
    if (line->is_error != 0) {
        uint8_t error = colors_mix_role(ROLE_ERROR, role);

        screen_put(screen, 0, row, '!', error);
        screen_text(screen, 2, row, line->text, error);
    } else {
        screen_text(screen, 2, row, line->text, role);
    }
}


/* The widgets. */

struct prompt_widget {
    struct layer *layer;
    struct prompt_session *session;     /* NULL for a question. */
    char question[PROMPT_MAX];
    char choices[32];
    int columns;
    int rows;
    enum prompt_state state;
    int answer;
    int scroll;                         /* Characters hidden at the left. */
    int prompt_row;                     /* The row with the line. */
    struct menu *popup;
    struct menu_def popup_def;
};


static void
widget_key(struct layer *layer, const struct layer_event *event);


static void
widget_mouse(struct layer *layer, const struct layer_event *event);


static void
widget_close(struct layer *layer);


static const struct layer_ops widget_ops = {
    widget_key,
    widget_mouse,
    widget_close,
    NULL
};


/* The offset of the first character which starts at the column or after it
 * (or the length); the column where it starts is stored in "start". */
static size_t
offset_of(const char *text, int column, int *start)
{
    size_t length = strlen(text);
    size_t at = 0;
    size_t taken = 0;

    while (at < length && (taken < conv_size(column) ||
                           buffer_char_columns(text, length, at) == 0)) {
        taken += buffer_char_columns(text, length, at);
        at += buffer_char_length(text, length, at);
    }
    *start = conv_uint_to_int(taken);

    return at;
}


static int
text_start(const struct prompt_widget *widget)
{
    return 1 + layer_text_width(widget->question);
}


/* Draw the live list of a buffer prompt above the line. */
static void
draw_live(struct prompt_widget *widget)
{
    struct screen *surface = widget->layer->surface;
    const struct prompt_session *session = widget->session;
    size_t top = 0;
    size_t shown;
    size_t room = conv_size(widget->prompt_row);
    size_t i;
    int row = widget->prompt_row;

    if (session->selected >= PROMPT_LIVE_LINES) {
        top = session->selected - PROMPT_LIVE_LINES + 1;
    }
    shown = session->matches - top;
    if (shown > room) {
        shown = room;
    }
    for (i = 0; i < shown; i++) {
        row--;
    }
    for (i = 0; i < shown; i++, row++) {
        char label[PROMPT_MAX * 2];
        int chosen = top + i == session->selected;
        uint8_t role = chosen != 0 ? LAYER_SELECT : LAYER_MENU;

        prompt_live_label(&session->buffers[session->ranked[top + i]], label,
                          sizeof label);
        screen_fill(surface, 0, row, widget->columns, 1, ' ', role);
        screen_text(surface, 1, row, label, role);
    }
}


static void
widget_draw(struct prompt_widget *widget)
{
    struct screen *surface = widget->layer->surface;
    int start = text_start(widget);
    int room = widget->columns - start - 1;
    int row = widget->prompt_row;

    if (row > 0) {
        layer_make_transparent(widget->layer);
    }
    screen_fill(surface, 0, row, widget->columns, 1, ' ', LAYER_PROMPT);
    screen_text(surface, 1, row, widget->question, LAYER_PROMPT);
    if (widget->session != NULL) {
        const struct prompt_line *line = &widget->session->line;
        int cursor = conv_uint_to_int(buffer_text_columns(line->text,
                                                          line->cursor));
        struct cell *cell;
        size_t from;
        int first = 0;

        if (room < 1) {
            room = 1;
        }
        if (cursor < widget->scroll) {
            widget->scroll = cursor;
        }
        if (cursor >= widget->scroll + room) {
            widget->scroll = cursor - room + 1;
        }
        from = offset_of(line->text, widget->scroll, &first);
        widget->scroll = first;
        screen_text(surface, start, row, line->text + from,
                    LAYER_PROMPT);
        cell = screen_cell(surface, start + cursor - widget->scroll, row);
        if (cell != NULL) {
            cell->role = colors_reverse_role(LAYER_PROMPT);
        }
        if (row > 0) {
            draw_live(widget);
        }
    }
}


/* Free the menu of choices (not while it is running). */
static void
close_popup(struct prompt_widget *widget)
{
    if (widget->popup != NULL) {
        menu_free(widget->popup);
        menu_def_free(&widget->popup_def);
        widget->popup = NULL;
    }
}


static void
popup_done(void *context, struct menu *menu)
{
    struct prompt_widget *widget = context;

    size_t pick = conv_size(menu_result(menu));

    if (pick > 0 && widget->session != NULL &&
        pick <= widget->session->choices.count) {
        prompt_session_choose(widget->session,
                              widget->session->choices.items[pick - 1]);
    }
    widget_draw(widget);
}


static void
open_popup(struct prompt_widget *widget)
{
    struct prompt_session *session = widget->session;
    struct layer_stack *stack = widget->layer->stack;
    int start = text_start(widget);

    close_popup(widget);
    if (stack == NULL ||
        menu_def_from_strings(session->choices.items, session->choices.count,
                              &widget->popup_def) != 0) {
        return;
    }
    widget->popup = menu_new(&widget->popup_def, "", widget->columns,
                             widget->rows - 1, start, 0);
    if (widget->popup == NULL) {
        menu_def_free(&widget->popup_def);

        return;
    }
    menu_place(widget->popup, start,
               widget->rows - 1 - menu_layer(widget->popup)->surface->rows);
    menu_set_done(widget->popup, popup_done, widget);
    layer_stack_push(stack, menu_layer(widget->popup));
}


static void
widget_key(struct layer *layer, const struct layer_event *event)
{
    struct prompt_widget *widget = layer->data;

    if (widget->state != PROMPT_EDITING) {
        return;
    }
    if (widget->session == NULL) {
        int result = prompt_choice(widget->choices, event->name, event->text);

        if (result >= 0) {
            widget->answer = result;
            widget->state = result == 0 ? PROMPT_CANCELLED : PROMPT_DONE;
            layer->finished = 1;
        }

        return;
    }
    widget->state = prompt_session_key(widget->session, event->name,
                                       event->text);
    if (widget->state != PROMPT_EDITING) {
        layer->finished = 1;
    } else if (widget->session->want_menu != 0) {
        open_popup(widget);
    }
    widget_draw(widget);
}


static void
widget_mouse(struct layer *layer, const struct layer_event *event)
{
    struct prompt_widget *widget = layer->data;
    struct prompt_session *session = widget->session;

    if (widget->state != PROMPT_EDITING || session == NULL ||
        event->action != LAYER_PRESS) {
        return;
    }
    if (event->button == 4 || event->button == 5) {
        if (mouse_wheel_enabled() == 0) {
            return;
        }
        prompt_session_key(session, event->button == 4 ? "Up" : "Down", "");
    } else if (event->button == 1 &&
               event->row == layer->y + widget->prompt_row &&
               event->column >= text_start(widget)) {
        prompt_line_place(&session->line,
                          widget->scroll + event->column - text_start(widget));
    }
    widget_draw(widget);
}


static void
widget_close(struct layer *layer)
{
    struct prompt_widget *widget = layer->data;

    widget->state = PROMPT_CANCELLED;
    layer->finished = 1;
}


/* A widget whose layer is "height" rows high at the bottom of the screen; the
 * line is in the last row. */
static struct prompt_widget *
widget_new(const char *question, int columns, int rows, int height)
{
    struct prompt_widget *widget = calloc(1, sizeof *widget);

    if (widget == NULL) {
        return NULL;
    }
    snprintf(widget->question, sizeof widget->question, "%s", question);
    widget->columns = columns;
    widget->rows = rows;
    widget->state = PROMPT_EDITING;
    if (height > rows) {
        height = rows;
    }
    widget->prompt_row = height - 1;
    widget->layer = layer_new(0, rows - height, columns, height, &widget_ops,
                              widget);
    if (widget->layer == NULL) {
        free(widget);

        return NULL;
    }

    return widget;
}


struct prompt_widget *
prompt_widget_line(struct prompt_session *session, const char *question,
                   int columns, int rows)
{
    int height = session->completion == PROMPT_COMPLETE_BUFFERS ?
        1 + PROMPT_LIVE_LINES : 1;
    struct prompt_widget *widget = widget_new(question, columns, rows,
                                              height);

    if (widget != NULL) {
        widget->session = session;
        widget_draw(widget);
    }

    return widget;
}


struct prompt_widget *
prompt_widget_choice(const char *question, const char *choices, int columns,
                     int rows)
{
    struct prompt_widget *widget = widget_new(question, columns, rows, 1);

    if (widget != NULL) {
        snprintf(widget->choices, sizeof widget->choices, "%s", choices);
        widget_draw(widget);
    }

    return widget;
}


void
prompt_widget_free(struct prompt_widget *widget)
{
    if (widget == NULL) {
        return;
    }
    close_popup(widget);
    layer_free(widget->layer);
    free(widget);
}


struct layer *
prompt_widget_layer(const struct prompt_widget *widget)
{
    return widget->layer;
}


enum prompt_state
prompt_widget_state(const struct prompt_widget *widget)
{
    return widget->state;
}


int
prompt_widget_answer(const struct prompt_widget *widget)
{
    return widget->answer;
}
