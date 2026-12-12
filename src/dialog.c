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

#include "dialog.h"

#include "buffer.h"
#include "colors.h"
#include "keynames.h"
#include "lang.h"
#include "menu.h"
#include "mouse.h"
#include "prompt.h"
#include "conv.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOX_HORIZONTAL 0x2550u
#define BOX_VERTICAL 0x2551u
#define BOX_TOP_LEFT 0x2554u
#define BOX_TOP_RIGHT 0x2557u
#define BOX_BOTTOM_LEFT 0x255au
#define BOX_BOTTOM_RIGHT 0x255du
#define SCROLL_TRACK 0x2591u
#define SCROLL_THUMB 0x2588u

#define LIST_IDLE LAYER_TEXT
#define MESSAGE_SIZE 256
#define ITEMS_MAX 100000
#define LEFT_MARGIN 2
#define TOP_MARGIN 1

enum control_type {
    CONTROL_TEXT,
    CONTROL_EDIT,
    CONTROL_CHECK,
    CONTROL_RADIO,
    CONTROL_BUTTON,
    CONTROL_LIST,
    CONTROL_SWATCH,
    CONTROL_GRID,
    CONTROL_COLOR,
    CONTROL_SAMPLE,
    CONTROL_CUSTOM
};

/* The color grid: the 256 palette numbers as 16 columns and 16 rows of cells
 * of two columns, with a row of marks under it for the column of the cursor,
 * a row with the number and a row which says which field Enter sets.  The
 * mark of the row of the cursor is in the column left of the grid, and the
 * cell of the cursor has brackets in the color of the text of the dialog (a
 * color which is the color of the dialog, white in the built-in scheme, has
 * no other mark in its own cell). */
#define GRID_SIDE 16
#define GRID_CELLS 256
#define GRID_CELL_WIDTH 2
#define GRID_WIDTH (GRID_SIDE * GRID_CELL_WIDTH)
#define GRID_HEIGHT (GRID_SIDE + 3)

/* What a color of a swatch is: a DOS color (0 to 15), the color of the
 * dialog (the text and its background), or the number in an int field. */
#define SWATCH_DIALOG (-1)
#define SWATCH_FIELD (-2)
#define DOS_COLOR_MAX 15
#define FIELD_COLOR_MAX 255

/* The names which a sample reads, in the order of its description: the
 * brace style, the indent step, the tab interval, the use of tabs and the
 * colors of the six classes (docs/DIALOG-DESIGN.txt). */
#define SAMPLE_REFS (4 + LANG_CLASS_COUNT)

enum edit_kind {
    EDIT_STRING,
    EDIT_FILE,
    EDIT_INT,
    EDIT_NONBLANK,
    EDIT_CHOICE,
    EDIT_PASSWORD
};

struct control {
    enum control_type type;
    char name[DIALOG_LABEL];
    int x;
    int y;
    int width;
    int height;
    char label[DIALOG_LABEL];
    int hot_offset;
    uint32_t hot;
    char value[DIALOG_LABEL];       /* The value of a radio button. */
    int is_default;
    int is_cancel;
    int checked;
    enum edit_kind kind;
    struct prompt_session session;
    int scroll;
    char **items;
    size_t item_count;
    int items_n;                    /* The same number, as an int. */
    int selected;                   /* An item, or minus one for none. */
    int top;
    char prefix[DIALOG_NAME];       /* What was typed to find an item. */
    int color_fg;                   /* A swatch: a color, or SWATCH_*. */
    int color_bg;
    char field_fg[DIALOG_NAME];     /* The int field of SWATCH_FIELD. */
    char field_bg[DIALOG_NAME];
    int pressable;                  /* A click on a swatch ends the dialog. */
    int cursor;                     /* A grid or color field: 0 to 255. */
    int roles;                      /* A list of the roles: see rolelist. */
    int role_shown;                 /* The role in the fields, or minus one. */
    char refs[SAMPLE_REFS][DIALOG_NAME];    /* The fields of a sample. */
    int custom;                     /* The control type, see control_types. */
    int64_t state;                  /* The int state of a defined control. */
};

/* The control types which macros define by name (dialog_type_define).  The
 * commands of a type are named by their module and name, as the macro
 * language writes them; an empty command is none. */
#define CONTROL_TYPES 16
#define DIALOG_COMMAND 96

struct defined_type {
    int used;
    char name[DIALOG_NAME];
    char draw[DIALOG_COMMAND];
    char key[DIALOG_COMMAND];
    char click[DIALOG_COMMAND];
    char hover[DIALOG_COMMAND];
    char focus[DIALOG_COMMAND];
};

static struct defined_type control_types[CONTROL_TYPES];
static struct dialog_hooks hooks;

struct dialog {
    char title[DIALOG_LABEL];
    int width;
    int height;
    struct control *controls;
    int count;
    int focus;
    struct layer *layer;
    int columns;
    int rows;
    int done;
    int accepted;
    char button[DIALOG_LABEL];
    char error[DIALOG_LABEL * 2];
    struct menu *popup;
    struct menu_def popup_def;
    int popup_control;
    int drag;                       /* The list box being dragged, or -1. */
    int start_focus;                /* The focus of the next run, or -1. */
    int grid_target;                /* The field a grid sets, or -1. */
    int held;                       /* The button the mouse holds, or -1. */
    int held_over;                  /* Whether the mouse is still on it. */
    int hover_cell;                 /* The grid cell the pointer is over, or -1. */
};


static void
dialog_key(struct layer *layer, const struct layer_event *event);


static void
dialog_mouse(struct layer *layer, const struct layer_event *event);


static void
dialog_close(struct layer *layer);


static void
roles_follow(struct dialog *dialog);


static const struct layer_ops dialog_ops = {
    dialog_key,
    dialog_mouse,
    dialog_close,
    NULL
};


/* Items. */

static void
items_clear(struct control *control)
{
    size_t i;

    for (i = 0; i < control->item_count; i++) {
        free(control->items[i]);
    }
    free(control->items);
    control->items = NULL;
    control->item_count = 0;
    control->items_n = 0;
}


/* Replace the items by copies.  Returns nonzero if there are too many or
 * memory is short (the control has no items then). */
static int
items_set(struct control *control, char *const *items, size_t count)
{
    size_t i;

    items_clear(control);
    if (count > ITEMS_MAX) {
        return 1;
    }
    if (count == 0) {
        return 0;
    }
    control->items = calloc(count, sizeof *control->items);
    if (control->items == NULL) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        control->items[i] = malloc(strlen(items[i]) + 1);
        if (control->items[i] == NULL) {
            control->item_count = i;
            items_clear(control);

            return 1;
        }
        strcpy(control->items[i], items[i]);
        control->items_n++;
    }
    control->item_count = count;

    return 0;
}


/* The control which holds the items has a text which is one of them. */
static void
choice_show(struct control *control)
{
    if (control->selected >= 0 && control->selected < control->items_n) {
        prompt_start(&control->session.line, control->items[control->selected]);
    } else {
        prompt_start(&control->session.line, "");
    }
}


/* Parsing. */

struct token {
    char text[DIALOG_LABEL];
    int quoted;
};

struct scan {
    const char *at;
};


/* Take the next token: a word, or a string in double quotes with \" and \\.
 * Returns 1 for a token, 0 at the end of the line, and -1 for a string which
 * does not end or is too long. */
static int
next_token(struct scan *scan, struct token *token)
{
    size_t used = 0;

    while (*scan->at == ' ') {
        scan->at++;
    }
    token->quoted = 0;
    if (*scan->at == '\0') {
        return 0;
    }
    if (*scan->at == '"') {
        token->quoted = 1;
        scan->at++;
        while (*scan->at != '"') {
            if (*scan->at == '\0' || used + 1 >= sizeof token->text) {
                return -1;
            }
            if (*scan->at == '\\' &&
                (scan->at[1] == '"' || scan->at[1] == '\\')) {
                scan->at++;
            }
            token->text[used] = *scan->at;
            used++;
            scan->at++;
        }
        scan->at++;
        token->text[used] = '\0';

        return 1;
    }
    while (*scan->at != ' ' && *scan->at != '\0') {
        if (used + 1 >= sizeof token->text) {
            return -1;
        }
        token->text[used] = *scan->at;
        used++;
        scan->at++;
    }
    token->text[used] = '\0';

    return 1;
}


static int
fail(char *message, const char *text)
{
    snprintf(message, MESSAGE_SIZE, "%s", text);

    return 1;
}


/* A word (not in quotes) is required. */
static int
need_word(struct scan *scan, struct token *token, const char *what,
          char *message)
{
    int rc = next_token(scan, token);

    if (rc < 0) {
        return fail(message, "a string does not end or is too long");
    }
    if (rc == 0 || token->quoted != 0) {
        snprintf(message, MESSAGE_SIZE, "%s is expected", what);

        return 1;
    }

    return 0;
}


/* A string in quotes is required. */
static int
need_string(struct scan *scan, struct token *token, const char *what,
            char *message)
{
    int rc = next_token(scan, token);

    if (rc < 0) {
        return fail(message, "a string does not end or is too long");
    }
    if (rc == 0 || token->quoted == 0) {
        snprintf(message, MESSAGE_SIZE,
                 "%s is expected in double quotes", what);

        return 1;
    }

    return 0;
}


static int
need_number(struct scan *scan, int *value, const char *what, char *message)
{
    struct token token;
    int number = 0;
    size_t i;

    if (need_word(scan, &token, what, message) != 0) {
        return 1;
    }
    for (i = 0; token.text[i] != '\0'; i++) {
        if (token.text[i] < '0' || token.text[i] > '9' || i >= 4) {
            snprintf(message, MESSAGE_SIZE,
                     "%s must be a number from 0 to 9999", what);

            return 1;
        }
        number = number * 10 + (token.text[i] - '0');
    }
    if (i == 0) {
        snprintf(message, MESSAGE_SIZE,
                 "%s must be a number from 0 to 9999", what);

        return 1;
    }
    *value = number;

    return 0;
}


static int
valid_name(const char *name)
{
    size_t i;

    if (name[0] == '\0' || strlen(name) >= DIALOG_NAME) {
        return 0;
    }
    for (i = 0; name[i] != '\0'; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_')) {
            return 0;
        }
    }

    return 1;
}


static struct control *
find_control(const struct dialog *dialog, const char *name)
{
    int i;

    if (name[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < dialog->count; i++) {
        if (dialog->controls[i].type != CONTROL_TEXT &&
            strcmp(dialog->controls[i].name, name) == 0) {
            return &dialog->controls[i];
        }
    }

    return NULL;
}


/* The width in cells which a control takes. */
static int
control_width(const struct control *control)
{
    switch (control->type) {
    case CONTROL_TEXT:
        return layer_text_width(control->label);
    case CONTROL_CHECK:
    case CONTROL_RADIO:
        return 4 + layer_text_width(control->label);
    case CONTROL_BUTTON:
        return 4 + layer_text_width(control->label);
    case CONTROL_EDIT:
    case CONTROL_LIST:
    case CONTROL_SWATCH:
    case CONTROL_SAMPLE:
    case CONTROL_COLOR:
    case CONTROL_CUSTOM:
        return control->width;
    case CONTROL_GRID:
        return GRID_WIDTH;
    default:
        break;
    }

    return 0;
}


static int
control_height(const struct control *control)
{
    if (control->type == CONTROL_GRID) {
        return GRID_HEIGHT;
    }
    if (control->type == CONTROL_CUSTOM) {
        return control->height;
    }

    return control->type == CONTROL_LIST || control->type == CONTROL_SAMPLE ?
        control->height : 1;
}


/* Read the label of a control into it. */
static int
read_label(struct control *control, const char *text, char *message)
{
    if (layer_parse_label(text, control->label, sizeof control->label,
                          &control->hot_offset, &control->hot) != 0 &&
        control->type != CONTROL_TEXT) {
        return fail(message, "the label is empty or too long");
    }

    return 0;
}


static int
check_place(const struct dialog *dialog, const struct control *control,
            char *message)
{
    if (control->x < 0 || control->y < 0 ||
        control->x + control_width(control) > dialog->width ||
        control->y + control_height(control) > dialog->height) {
        return fail(message, "the control does not fit in the dialog");
    }

    return 0;
}


static int
check_unique(const struct dialog *dialog, const char *name, char *message)
{
    if (find_control(dialog, name) != NULL) {
        snprintf(message, MESSAGE_SIZE, "the name %s is used twice", name);

        return 1;
    }

    return 0;
}


/* Read the rest of the line: the flags after a control. */
static int
parse_flags(struct scan *scan, struct control *control, int allow_default,
            int allow_cancel, char *message)
{
    struct token token;
    int rc;

    while ((rc = next_token(scan, &token)) != 0) {
        if (rc < 0) {
            return fail(message, "a string does not end or is too long");
        }
        if (token.quoted == 0 && strcmp(token.text, "on") == 0 &&
            (control->type == CONTROL_CHECK ||
             control->type == CONTROL_RADIO)) {
            control->checked = 1;
        } else if (token.quoted == 0 && strcmp(token.text, "default") == 0 &&
                   allow_default != 0) {
            control->is_default = 1;
        } else if (token.quoted == 0 && strcmp(token.text, "cancel") == 0 &&
                   allow_cancel != 0) {
            control->is_cancel = 1;
        } else {
            snprintf(message, MESSAGE_SIZE, "unexpected %s", token.text);

            return 1;
        }
    }

    return 0;
}


static int
valid_integer(const char *text, int partial)
{
    size_t i = 0;
    size_t digits = 0;

    if (text[0] == '-') {
        i = 1;
    }
    for (; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        digits++;
    }

    return digits <= DIALOG_INT_DIGITS && (partial != 0 || digits > 0);
}


static const struct {
    const char *name;
    enum edit_kind kind;
} edit_kinds[] = {
    { "string", EDIT_STRING },
    { "file", EDIT_FILE },
    { "int", EDIT_INT },
    { "nonblank", EDIT_NONBLANK },
    { "list", EDIT_CHOICE },
    { "password", EDIT_PASSWORD }
};


static void
free_strings(char **strings, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(strings[i]);
    }
}


/* Parse "edit NAME X Y WIDTH KIND "initial" ["choice" ...]", or, for a field
 * which is not a list, "edit NAME X Y WIDTH KIND "initial" [select]": the
 * word select shows the initial text selected. */
static int
parse_edit(struct dialog *dialog, struct control *control, struct scan *scan,
           char *message)
{
    struct token token;
    char initial[DIALOG_LABEL];
    size_t i;
    int found = 0;
    int select_text = 0;
    int rc;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_word(scan, &token, "the kind of the field", message) != 0) {
        return 1;
    }
    for (i = 0; i < sizeof edit_kinds / sizeof edit_kinds[0]; i++) {
        if (strcmp(token.text, edit_kinds[i].name) == 0) {
            control->kind = edit_kinds[i].kind;
            found = 1;
        }
    }
    if (found == 0) {
        snprintf(message, MESSAGE_SIZE, "the kind of the field %s is not known "
                 "(string, file, int, nonblank, list)", token.text);

        return 1;
    }
    if (control->width < 1) {
        return fail(message, "the width must be at least 1");
    }
    if (need_string(scan, &token, "the initial text", message) != 0) {
        return 1;
    }
    snprintf(initial, sizeof initial, "%s", token.text);
    if (control->kind == EDIT_CHOICE) {
        char *choices[64];
        size_t count = 0;
        int chosen = 0;

        while ((rc = next_token(scan, &token)) != 0) {
            char *copy;

            if (rc < 0 || token.quoted == 0) {
                free_strings(choices, count);

                return fail(message, "a choice is expected in double quotes");
            }
            if (count >= 64) {
                free_strings(choices, count);

                return fail(message, "a list field has at most 64 choices");
            }
            copy = malloc(strlen(token.text) + 1);
            if (copy == NULL) {
                free_strings(choices, count);

                return fail(message, "out of memory");
            }
            strcpy(copy, token.text);
            choices[count] = copy;
            count++;
        }
        if (count == 0) {
            free_strings(choices, count);

            return fail(message, "a list field needs choices");
        }
        rc = items_set(control, choices, count);
        control->selected = 0;
        for (i = 0; i < count; i++) {
            if (strcmp(choices[i], initial) == 0) {
                control->selected = chosen;
                found = 2;
            }
            chosen++;
        }
        free_strings(choices, count);
        if (rc != 0) {
            return fail(message, "out of memory");
        }
        if (found != 2 && initial[0] != '\0') {
            return fail(message, "the initial text is not one of the choices");
        }
        prompt_session_start(&control->session, "", prompt_default_services(),
                             "", PROMPT_COMPLETE_NONE, NULL, 0);
        choice_show(control);

        return 0;
    }
    rc = next_token(scan, &token);
    if (rc != 0) {
        if (rc < 0 || token.quoted != 0 || strcmp(token.text, "select") != 0 ||
            next_token(scan, &token) != 0) {
            return fail(message, "only a list field has choices");
        }
        select_text = 1;
    }
    if (control->kind == EDIT_INT && valid_integer(initial, 0) == 0 &&
        initial[0] != '\0') {
        return fail(message, "the initial text is not a number");
    }
    prompt_session_start(&control->session, initial, prompt_default_services(),
                         "", control->kind == EDIT_FILE ?
                         PROMPT_COMPLETE_FILES : PROMPT_COMPLETE_NONE, NULL,
                         0);
    if (select_text != 0) {
        prompt_session_select_all(&control->session);
    }

    return 0;
}


static int
parse_list(struct dialog *dialog, struct control *control, struct scan *scan,
           char *message)
{
    struct token token;
    char *items[1024];
    size_t count = 0;
    int rc;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_number(scan, &control->height, "the height", message) != 0) {
        return 1;
    }
    if (control->width < 3 || control->height < 3) {
        return fail(message, "a list box is at least 3 wide and 3 high");
    }
    while ((rc = next_token(scan, &token)) != 0) {
        char *copy;

        if (rc < 0 || token.quoted == 0) {
            free_strings(items, count);

            return fail(message, "an item is expected in double quotes");
        }
        if (count >= sizeof items / sizeof items[0]) {
            free_strings(items, count);

            return fail(message, "too many items");
        }
        copy = malloc(strlen(token.text) + 1);
        if (copy == NULL) {
            free_strings(items, count);

            return fail(message, "out of memory");
        }
        strcpy(copy, token.text);
        items[count] = copy;
        count++;
    }
    rc = items_set(control, items, count);
    free_strings(items, count);
    if (rc != 0) {
        return fail(message, "out of memory");
    }
    control->selected = count > 0 ? 0 : -1;

    return 0;
}


/*
 * Parse "rolelist NAME X Y WIDTH HEIGHT FG BG": a list box with one item for
 * each role of the color scheme (colors.h), item N being the role N.  Each
 * row shows the name of the role in the colors of the role, so that the
 * places where the foreground and the background of every role are chosen
 * are all on the screen, and two small patches at its end with the
 * foreground and the background of the role.  The value is the name of the
 * role chosen.  The fields FG and BG are the color fields which show the
 * colors of the chosen role; roles_follow sets them when the choice moves.
 */
static int
parse_rolelist(struct dialog *dialog, struct control *control,
               struct scan *scan, char *message)
{
    struct token token;
    char names[ROLE_COUNT][COLORS_NAME_MAX];
    char *items[ROLE_COUNT];
    size_t count;
    int rc;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_number(scan, &control->height, "the height", message) != 0) {
        return 1;
    }
    if (control->width < 12 || control->height < 3) {
        return fail(message, "a list of roles is at least 12 wide and 3 "
                    "high");
    }
    if (need_word(scan, &token, "the field of the foreground", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the field names must be letters, digits and "
                    "underscores, 31 at most");
    }
    snprintf(control->field_fg, DIALOG_NAME, "%.31s", token.text);
    if (need_word(scan, &token, "the field of the background", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the field names must be letters, digits and "
                    "underscores, 31 at most");
    }
    snprintf(control->field_bg, DIALOG_NAME, "%.31s", token.text);
    if (next_token(scan, &token) != 0) {
        return fail(message, "nothing may follow a list of roles");
    }
    for (count = 0; count < ROLE_COUNT; count++) {
        snprintf(names[count], sizeof names[count], "%s",
                 colors_role_name(colors_role_of(conv_uint_to_int(count))));
        items[count] = names[count];
    }
    rc = items_set(control, items, count);
    if (rc != 0) {
        return fail(message, "out of memory");
    }
    control->selected = 0;
    control->roles = 1;
    control->role_shown = -1;

    return 0;
}


/* Whether the control holds a color which a grid can set. */
static int
takes_color(const struct control *control)
{
    return control->type == CONTROL_COLOR ||
        (control->type == CONTROL_EDIT && control->kind == EDIT_INT);
}


/* Read the color of a swatch: a number from 0 to 15, the word "dialog", or
 * the name of an int field which is defined above. */
static int
parse_swatch_color(const struct dialog *dialog, const struct token *token,
                   int *color, char *field, char *message)
{
    const struct control *other;
    int number = 0;
    size_t i;

    field[0] = '\0';
    if (token->text[0] >= '0' && token->text[0] <= '9') {
        for (i = 0; token->text[i] != '\0'; i++) {
            if (token->text[i] < '0' || token->text[i] > '9' || i >= 2) {
                return fail(message, "a color is a number from 0 to 15");
            }
            number = number * 10 + (token->text[i] - '0');
        }
        if (number > DOS_COLOR_MAX) {
            return fail(message, "a color is a number from 0 to 15");
        }
        *color = number;

        return 0;
    }
    if (strcmp(token->text, "dialog") == 0) {
        *color = SWATCH_DIALOG;

        return 0;
    }
    other = find_control(dialog, token->text);
    if (other == NULL || takes_color(other) == 0) {
        snprintf(message, MESSAGE_SIZE,
                 "%s is not an int or color field defined above", token->text);

        return 1;
    }
    *color = SWATCH_FIELD;
    snprintf(field, DIALOG_NAME, "%.31s", token->text);

    return 0;
}


/* Parse "sample NAME X Y WIDTH HEIGHT STYLE INDENT TAB TABS COMMENT STRING
 * CHARACTER KEYWORD NUMBER PREPROCESSOR": a few lines of code (the items,
 * which have the form of the lines of a template) drawn as the fields which
 * are named say.  Every name is a control which is defined above. */
static int
parse_sample(struct dialog *dialog, struct control *control,
             struct scan *scan, char *message)
{
    struct token token;
    size_t i;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_number(scan, &control->height, "the height", message) != 0) {
        return 1;
    }
    if (control->width < 1 || control->height < 1) {
        return fail(message, "a sample is at least 1 by 1");
    }
    for (i = 0; i < SAMPLE_REFS; i++) {
        if (need_word(scan, &token, "the name of a field", message) != 0) {
            return 1;
        }
        if (find_control(dialog, token.text) == NULL) {
            snprintf(message, MESSAGE_SIZE,
                     "%s is not a control defined above", token.text);

            return 1;
        }
        snprintf(control->refs[i], sizeof control->refs[i], "%.31s",
                 token.text);
    }

    return 0;
}


/* Parse "swatch NAME X Y WIDTH "text" FOREGROUND BACKGROUND [press]". */
static int
parse_swatch(struct dialog *dialog, struct control *control,
             struct scan *scan, char *message)
{
    struct token token;
    int rc;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_string(scan, &token, "the text", message) != 0) {
        return 1;
    }
    if (control->width < 1) {
        return fail(message, "a swatch is at least 1 wide");
    }
    snprintf(control->label, sizeof control->label, "%s", token.text);
    if (layer_text_width(control->label) > control->width) {
        return fail(message, "the text is wider than the swatch");
    }
    if (need_word(scan, &token, "the foreground color", message) != 0 ||
        parse_swatch_color(dialog, &token, &control->color_fg,
                           control->field_fg, message) != 0 ||
        need_word(scan, &token, "the background color", message) != 0 ||
        parse_swatch_color(dialog, &token, &control->color_bg,
                           control->field_bg, message) != 0) {
        return 1;
    }
    while ((rc = next_token(scan, &token)) != 0) {
        if (rc < 0) {
            return fail(message, "a string does not end or is too long");
        }
        if (token.quoted == 0 && strcmp(token.text, "press") == 0) {
            control->pressable = 1;
        } else {
            snprintf(message, MESSAGE_SIZE, "unexpected %s", token.text);

            return 1;
        }
    }

    return 0;
}


/* Parse "color NAME X Y WIDTH [VALUE]": a field which holds a palette number
 * and shows it as a patch of that color between brackets. */
static int
parse_color_field(struct dialog *dialog, struct control *control,
                  struct scan *scan, char *message)
{
    struct token token;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0) {
        return 1;
    }
    if (control->width < 3) {
        return fail(message, "a color field is at least 3 cells wide");
    }
    if (next_token(scan, &token) != 0) {
        char *end = NULL;
        long number = strtol(token.text, &end, 10);

        if (end == token.text || *end != '\0' || number < 0 ||
            number >= GRID_CELLS) {
            return fail(message, "a color is a number from 0 to 255");
        }
        control->cursor = conv_int(number);
        if (next_token(scan, &token) != 0) {
            return fail(message, "nothing may follow the color");
        }
    }

    return 0;
}


/* Parse "grid NAME X Y": the color grid.  It needs a column at its left for
 * the mark of the row, so X is at least 1. */
/* The index of the defined control type of that name, or minus one. */
static int
type_find(const char *name)
{
    int i;

    for (i = 0; i < CONTROL_TYPES; i++) {
        if (control_types[i].used != 0 &&
            strcmp(control_types[i].name, name) == 0) {
            return i;
        }
    }

    return -1;
}


/* The line "control TYPE NAME X Y WIDTH HEIGHT" of a control of a defined
 * type: the type must be defined, the name must be new, and the control is at
 * least one cell wide and high. */
static int
parse_custom(struct dialog *dialog, struct control *control, struct scan *scan,
             char *message)
{
    struct token token;
    int index;

    if (need_word(scan, &token, "the control type", message) != 0) {
        return 1;
    }
    index = type_find(token.text);
    if (index < 0) {
        return fail(message, "the control type is not defined");
    }
    control->custom = index;
    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0 ||
        need_number(scan, &control->width, "the width", message) != 0 ||
        need_number(scan, &control->height, "the height", message) != 0) {
        return 1;
    }
    if (control->width < 1 || control->height < 1) {
        return fail(message, "a control is at least one cell wide and high");
    }
    if (next_token(scan, &token) != 0) {
        return fail(message, "nothing may follow a control");
    }

    return 0;
}


static int
parse_grid(struct dialog *dialog, struct control *control, struct scan *scan,
           char *message)
{
    struct token token;

    if (need_word(scan, &token, "the name", message) != 0) {
        return 1;
    }
    if (valid_name(token.text) == 0) {
        return fail(message, "the name must be letters, digits and "
                    "underscores, 31 at most");
    }
    if (check_unique(dialog, token.text, message) != 0) {
        return 1;
    }
    snprintf(control->name, sizeof control->name, "%s", token.text);
    if (need_number(scan, &control->x, "the column", message) != 0 ||
        need_number(scan, &control->y, "the row", message) != 0) {
        return 1;
    }
    if (control->x < 1) {
        return fail(message, "a grid is at column 1 or more");
    }
    if (next_token(scan, &token) != 0) {
        return fail(message, "nothing may follow a grid");
    }

    return 0;
}


/* Parse one line which holds a control.  The control is the next free one of
 * the dialog (not counted until this returns zero). */
static int
parse_control(struct dialog *dialog, const char *keyword, struct scan *scan,
              char *message)
{
    struct control *control;
    struct token token;

    if (dialog->count >= DIALOG_CONTROLS) {
        return fail(message, "too many controls");
    }
    control = &dialog->controls[dialog->count];
    memset(control, 0, sizeof *control);
    control->hot_offset = -1;
    control->selected = -1;
    if (strcmp(keyword, "text") == 0) {
        control->type = CONTROL_TEXT;
        if (need_number(scan, &control->x, "the column", message) != 0 ||
            need_number(scan, &control->y, "the row", message) != 0 ||
            need_string(scan, &token, "the text", message) != 0 ||
            read_label(control, token.text, message) != 0 ||
            parse_flags(scan, control, 0, 0, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "edit") == 0) {
        control->type = CONTROL_EDIT;
        if (parse_edit(dialog, control, scan, message) != 0) {
            items_clear(control);

            return 1;
        }
    } else if (strcmp(keyword, "list") == 0) {
        control->type = CONTROL_LIST;
        if (parse_list(dialog, control, scan, message) != 0) {
            items_clear(control);

            return 1;
        }
    } else if (strcmp(keyword, "rolelist") == 0) {
        control->type = CONTROL_LIST;
        if (parse_rolelist(dialog, control, scan, message) != 0) {
            items_clear(control);

            return 1;
        }
    } else if (strcmp(keyword, "swatch") == 0) {
        control->type = CONTROL_SWATCH;
        if (parse_swatch(dialog, control, scan, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "sample") == 0) {
        control->type = CONTROL_SAMPLE;
        if (parse_sample(dialog, control, scan, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "color") == 0) {
        control->type = CONTROL_COLOR;
        if (parse_color_field(dialog, control, scan, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "grid") == 0) {
        control->type = CONTROL_GRID;
        if (parse_grid(dialog, control, scan, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "control") == 0) {
        control->type = CONTROL_CUSTOM;
        if (parse_custom(dialog, control, scan, message) != 0) {
            return 1;
        }
    } else if (strcmp(keyword, "radio") == 0) {
        control->type = CONTROL_RADIO;
        if (need_word(scan, &token, "the name of the group", message) != 0 ||
            valid_name(token.text) == 0) {
            if (message[0] == '\0') {
                return fail(message, "the name must be letters, digits and "
                            "underscores, 31 at most");
            }

            return 1;
        }
        snprintf(control->name, sizeof control->name, "%s", token.text);
        if (need_word(scan, &token, "the value", message) != 0) {
            return 1;
        }
        snprintf(control->value, sizeof control->value, "%s", token.text);
        if (need_number(scan, &control->x, "the column", message) != 0 ||
            need_number(scan, &control->y, "the row", message) != 0 ||
            need_string(scan, &token, "the label", message) != 0 ||
            read_label(control, token.text, message) != 0 ||
            parse_flags(scan, control, 0, 0, message) != 0) {
            return 1;
        }
    } else {
        control->type = keyword[0] == 'c' ? CONTROL_CHECK : CONTROL_BUTTON;
        if (need_word(scan, &token, "the name", message) != 0) {
            return 1;
        }
        if (valid_name(token.text) == 0) {
            return fail(message, "the name must be letters, digits and "
                        "underscores, 31 at most");
        }
        if (check_unique(dialog, token.text, message) != 0) {
            return 1;
        }
        snprintf(control->name, sizeof control->name, "%s", token.text);
        if (need_number(scan, &control->x, "the column", message) != 0 ||
            need_number(scan, &control->y, "the row", message) != 0 ||
            need_string(scan, &token, "the label", message) != 0 ||
            read_label(control, token.text, message) != 0 ||
            parse_flags(scan, control, control->type == CONTROL_BUTTON,
                        control->type == CONTROL_BUTTON, message) != 0) {
            return 1;
        }
    }
    if (check_place(dialog, control, message) != 0) {
        items_clear(control);

        return 1;
    }
    if (control->type == CONTROL_RADIO) {
        int i;

        for (i = 0; i < dialog->count; i++) {
            struct control *other = &dialog->controls[i];

            if (strcmp(other->name, control->name) != 0 ||
                other->type == CONTROL_TEXT) {
                continue;
            }
            if (other->type != CONTROL_RADIO) {
                return fail(message, "the name of the group is used by "
                            "another control");
            }
            if (strcmp(other->value, control->value) == 0) {
                return fail(message, "the value is used twice in the group");
            }
            if (other->checked != 0 && control->checked != 0) {
                return fail(message, "two radio buttons of a group are on");
            }
        }
    }
    dialog->count++;

    return 0;
}


static void
release_controls(struct dialog *dialog)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        items_clear(&dialog->controls[i]);
        prompt_session_free(&dialog->controls[i].session);
    }
    free(dialog->controls);
    dialog->controls = NULL;
    dialog->count = 0;
}


/* The first radio button of each group is on if no button is. */
static void
default_radios(struct dialog *dialog)
{
    int i;
    int j;

    for (i = 0; i < dialog->count; i++) {
        struct control *first = &dialog->controls[i];
        int any = 0;

        if (first->type != CONTROL_RADIO) {
            continue;
        }
        for (j = 0; j < dialog->count; j++) {
            if (dialog->controls[j].type == CONTROL_RADIO &&
                strcmp(dialog->controls[j].name, first->name) == 0 &&
                dialog->controls[j].checked != 0) {
                any = 1;
            }
        }
        if (any == 0) {
            first->checked = 1;
        }
    }
}


int
dialog_parse(const char *text, struct dialog **result, char *error,
             size_t size)
{
    struct dialog *dialog = calloc(1, sizeof *dialog);
    const char *at = text;
    int line = 0;
    int have_header = 0;
    char message[MESSAGE_SIZE];

    *result = NULL;
    if (dialog == NULL) {
        snprintf(error, size, "line 0: out of memory");

        return 1;
    }
    dialog->controls = calloc(DIALOG_CONTROLS, sizeof *dialog->controls);
    if (dialog->controls == NULL) {
        free(dialog);
        snprintf(error, size, "line 0: out of memory");

        return 1;
    }
    dialog->drag = -1;
    dialog->held = -1;
    dialog->popup_control = -1;
    dialog->start_focus = -1;
    dialog->grid_target = -1;
    dialog->hover_cell = -1;
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        char text_line[512];
        struct scan scan;
        struct token keyword;
        int rc;

        line++;
        if (length >= sizeof text_line) {
            snprintf(error, size, "line %d: the line is too long", line);
            dialog_free(dialog);

            return 1;
        }
        memcpy(text_line, at, length);
        text_line[length] = '\0';
        at += length;
        if (*at == '\n') {
            at++;
        }
        scan.at = text_line;
        message[0] = '\0';
        rc = next_token(&scan, &keyword);
        if (rc == 0 || (keyword.quoted == 0 && keyword.text[0] == '#')) {
            continue;
        }
        if (rc < 0 || keyword.quoted != 0) {
            snprintf(error, size, "line %d: a keyword is expected", line);
            dialog_free(dialog);

            return 1;
        }
        if (strcmp(keyword.text, "dialog") == 0) {
            struct token title;

            if (have_header != 0) {
                rc = fail(message, "there is only one dialog line");
            } else if (need_number(&scan, &dialog->width, "the width",
                                   message) != 0 ||
                       need_number(&scan, &dialog->height, "the height",
                                   message) != 0 ||
                       need_string(&scan, &title, "the title", message) != 0 ||
                       next_token(&scan, &keyword) != 0) {
                rc = message[0] != '\0' ? 1 :
                    fail(message, "nothing may follow the title");
            } else if (dialog->width < 4 || dialog->height < 1) {
                rc = fail(message, "the dialog is at least 4 wide and "
                          "1 high");
            } else {
                snprintf(dialog->title, sizeof dialog->title, "%s",
                         title.text);
                have_header = 1;
                rc = 0;
            }
        } else if (have_header == 0) {
            rc = fail(message, "the first line must be the dialog line");
        } else if (strcmp(keyword.text, "text") == 0 ||
                   strcmp(keyword.text, "edit") == 0 ||
                   strcmp(keyword.text, "check") == 0 ||
                   strcmp(keyword.text, "radio") == 0 ||
                   strcmp(keyword.text, "button") == 0 ||
                   strcmp(keyword.text, "swatch") == 0 ||
                   strcmp(keyword.text, "sample") == 0 ||
                   strcmp(keyword.text, "grid") == 0 ||
                   strcmp(keyword.text, "control") == 0 ||
                   strcmp(keyword.text, "color") == 0 ||
                   strcmp(keyword.text, "rolelist") == 0 ||
                   strcmp(keyword.text, "list") == 0) {
            rc = parse_control(dialog, keyword.text, &scan, message);
        } else {
            snprintf(message, sizeof message, "the keyword %s is not known",
                     keyword.text);
            rc = 1;
        }
        if (rc != 0) {
            snprintf(error, size, "line %d: %s", line, message);
            dialog_free(dialog);

            return 1;
        }
    }
    if (have_header == 0) {
        snprintf(error, size, "line 1: the dialog line is missing");
        dialog_free(dialog);

        return 1;
    }
    default_radios(dialog);
    *result = dialog;

    return 0;
}


static void
close_popup(struct dialog *dialog)
{
    if (dialog->popup != NULL) {
        menu_free(dialog->popup);
        menu_def_free(&dialog->popup_def);
        dialog->popup = NULL;
    }
}


void
dialog_free(struct dialog *dialog)
{
    if (dialog == NULL) {
        return;
    }
    close_popup(dialog);
    layer_free(dialog->layer);
    release_controls(dialog);
    free(dialog);
}


/* Drawing. */

/* Write the label, and show the hot key in its colour (show_hot 1), or
 * underlined (2), or not at all (0). */
static void
draw_label(struct screen *surface, int x, int y, const struct control *control,
           uint8_t role, int show_hot)
{
    screen_text(surface, x, y, control->label, role);
    if (show_hot != 0 && control->hot_offset >= 0) {
        struct cell *cell = screen_cell(surface, x + control->hot_offset, y);

        if (cell != NULL && show_hot == 2) {
            /* On a button the hot key is underlined: the colors of the
             * button already give the label its best contrast. */
            cell->attr |= CELL_UNDERLINE;
        } else if (cell != NULL) {
            cell->role = colors_mix_role(LAYER_HOT, cell->role);
            cell->attr |= CELL_BOLD;
        }
    }
}


static void
draw_frame(const struct dialog *dialog)
{
    struct screen *surface = dialog->layer->surface;
    int width = surface->columns;
    int height = surface->rows;
    int i;

    screen_fill(surface, 0, 0, width, height, ' ', LAYER_TEXT);
    for (i = 1; i < width - 1; i++) {
        screen_put(surface, i, 0, BOX_HORIZONTAL, LAYER_TEXT);
        screen_put(surface, i, height - 1, BOX_HORIZONTAL, LAYER_TEXT);
    }
    for (i = 1; i < height - 1; i++) {
        screen_put(surface, 0, i, BOX_VERTICAL, LAYER_TEXT);
        screen_put(surface, width - 1, i, BOX_VERTICAL, LAYER_TEXT);
    }
    screen_put(surface, 0, 0, BOX_TOP_LEFT, LAYER_TEXT);
    screen_put(surface, width - 1, 0, BOX_TOP_RIGHT, LAYER_TEXT);
    screen_put(surface, 0, height - 1, BOX_BOTTOM_LEFT, LAYER_TEXT);
    screen_put(surface, width - 1, height - 1, BOX_BOTTOM_RIGHT,
               LAYER_TEXT);
    if (dialog->title[0] != '\0') {
        int title_width = layer_text_width(dialog->title);
        int start = (width - title_width - 2) / 2;

        if (start < 1) {
            start = 1;
        }
        screen_put(surface, start, 0, ' ', LAYER_TEXT);
        screen_text(surface, start + 1, 0, dialog->title, LAYER_TEXT);
        screen_put(surface, start + 1 + title_width, 0, ' ', LAYER_TEXT);
    }
}


static void
draw_edit(const struct dialog *dialog, int index)
{
    const struct control *control = &dialog->controls[index];
    struct control *writable = &dialog->controls[index];
    struct screen *surface = dialog->layer->surface;
    int x = control->x + LEFT_MARGIN;
    int y = control->y + TOP_MARGIN;
    int focused = dialog->focus == index;
    uint8_t role = focused != 0 ? colors_mix_role(LAYER_FIELD, LAYER_FOCUS) :
        LAYER_FIELD;
    const struct prompt_line *line = &control->session.line;
    int room = control->width;
    int cursor = 0;
    size_t at = 0;
    int i;

    if (control->kind == EDIT_CHOICE) {
        room--;
    }
    for (i = 0; i < control->width; i++) {
        screen_put(surface, x + i, y, ' ', role);
    }
    cursor = conv_uint_to_int(buffer_text_columns(line->text, line->cursor));
    if (room < 1) {
        room = 1;
    }
    if (cursor < writable->scroll) {
        writable->scroll = cursor;
    }
    if (cursor >= writable->scroll + room) {
        writable->scroll = cursor - room + 1;
    }
    {
        size_t taken = 0;
        char shown[PROMPT_MAX];
        size_t used;

        /* A wide character cut by the left edge is passed. */
        at = buffer_fit_columns(line->text, line->length,
                                conv_size(writable->scroll), &taken);
        if (taken < conv_size(writable->scroll) && at < line->length) {
            taken += buffer_char_columns(line->text, line->length, at);
            at += buffer_cluster_length(line->text, line->length, at);
            writable->scroll = conv_uint_to_int(taken);
        }
        used = buffer_fit_columns(line->text + at, line->length - at,
                                  conv_size(room), NULL);
        memcpy(shown, line->text + at, used);
        shown[used] = '\0';
        if (control->kind == EDIT_PASSWORD) {
            /* The text is never drawn: one star for each column of it. */
            size_t stars = buffer_text_columns(shown, used);

            if (stars >= sizeof shown) {
                stars = sizeof shown - 1;
            }
            memset(shown, '*', stars);
            shown[stars] = '\0';
        }
        if (control->session.select_all != 0) {
            screen_text(surface, x, y, shown, colors_reverse_role(role));
        } else {
            screen_text(surface, x, y, shown, role);
        }
    }
    if (control->kind == EDIT_CHOICE) {
        screen_put(surface, x + control->width - 1, y, 'v', role);
    } else if (focused != 0) {
        struct cell *cell = screen_cell(surface,
                                        x + cursor - writable->scroll, y);

        if (cell != NULL) {
            cell->role = colors_reverse_role(role);
        }
    }
}


/* Tell the screen where a control is and in which state (screen.h). */
static void
add_control(const struct dialog *dialog, enum screen_control_kind kind, int x,
            int y, int width, int height, unsigned int flags, int start,
            int length)
{
    struct screen_control control;

    control.kind = kind;
    control.column = x;
    control.row = y;
    control.width = width;
    control.height = height;
    control.flags = flags;
    control.start = start;
    control.length = length;
    screen_control_add(dialog->layer->surface, &control);
}


/* The row of a list of the roles: the name in the colors of the role (two
 * cells in from the left, after a mark which shows the chosen row), and at
 * the end the patches of its foreground and of its background. */
static void
draw_role_row(struct screen *surface, int x, int y, int width, int role,
              uint8_t chosen)
{
    const struct color_scheme *scheme = colors_active();
    uint8_t fg_patch = colors_pair_role(scheme->role_fg[role],
                                        scheme->role_fg[role], 0);
    uint8_t bg_patch = colors_pair_role(scheme->role_bg[role],
                                        scheme->role_bg[role], 0);
    const char *name = colors_role_name(colors_role_of(role));
    int i;

    screen_put(surface, x, y, chosen != LAYER_FIELD ? '>' : ' ', chosen);
    for (i = 2; i < width - 5; i++) {
        screen_put(surface, x + i, y, ' ', conv_uchar(role));
    }
    screen_text(surface, x + 2, y, name, conv_uchar(role));
    screen_fill(surface, x + width - 5, y, 2, 1, ' ', fg_patch);
    screen_fill(surface, x + width - 3, y, 2, 1, ' ', bg_patch);
}


static void
draw_list(const struct dialog *dialog, int index)
{
    const struct control *control = &dialog->controls[index];
    struct screen *surface = dialog->layer->surface;
    int x = control->x + LEFT_MARGIN;
    int y = control->y + TOP_MARGIN;
    int focused = dialog->focus == index;
    int track = control->height - 2;
    int most = control->items_n - control->height;
    int thumb = 0;
    int r;
    int i;

    for (r = 0; r < control->height; r++) {
        int item = control->top + r;
        uint8_t role = LAYER_FIELD;

        if (item == control->selected) {
            role = layer_highlight(focused != 0 ? LAYER_SELECT : LIST_IDLE,
                                   LAYER_FIELD);
        }
        for (i = 0; i < control->width - 1; i++) {
            screen_put(surface, x + i, y + r, ' ', role);
        }
        if (item < control->items_n) {
            char shown[DIALOG_LABEL];
            size_t length = strlen(control->items[item]);
            size_t used;

            if (control->roles != 0) {
                draw_role_row(surface, x, y + r, control->width - 1, item,
                              role);
            } else {
                if (length > sizeof shown - 8) {
                    length = sizeof shown - 8;
                }
                used = buffer_fit_columns(control->items[item], length,
                                          conv_size(control->width - 1),
                                          NULL);
                memcpy(shown, control->items[item], used);
                shown[used] = '\0';
                screen_text(surface, x, y + r, shown, role);
            }
        }
    }
    screen_put(surface, x + control->width - 1, y, '^', LAYER_TEXT);
    screen_put(surface, x + control->width - 1, y + control->height - 1, 'v',
               LAYER_TEXT);
    for (r = 0; r < track; r++) {
        screen_put(surface, x + control->width - 1, y + 1 + r, SCROLL_TRACK,
                   LAYER_TEXT);
    }
    if (most > 0 && track > 1) {
        thumb = control->top * (track - 1) / most;
    }
    screen_put(surface, x + control->width - 1, y + 1 + thumb, SCROLL_THUMB,
               LAYER_TEXT);
    add_control(dialog, SCREEN_CTL_BAR, x + control->width - 1, y, 1,
                control->height, most > 0 && track > 0 ? 0 : SCREEN_CTL_PLAIN,
                thumb, 1);
}


/* The role of the cells under the patch of a table entry (the front end
 * paints the exact color over the grid and the patches of fields, see
 * screen.h).  A patch has a role of the pool with exactly that color. */
static uint8_t
table_cell(int entry)
{
    unsigned int found = conv_uint(entry) % GRID_CELLS;

    return colors_pair_role(found, found, 0);
}


/* The role of a color of a swatch: a number from 0 to 15 is the number of
 * the terminal palette, the dialog is the colors of the dialog, and a field
 * gives its entry of the color table (the dialog's color if it holds none
 * from 0 to 255, as a field does while it is being typed).  The result is
 * the entry of the table. */
static unsigned int
swatch_color(const struct dialog *dialog, int color, const char *field,
             int foreground)
{
    unsigned int dialog_color = colors_role_entry(colors_active(), LAYER_TEXT,
                                                  foreground == 0);
    const struct control *other;
    const char *text;
    long number;
    char *end = NULL;

    if (color >= 0 && color <= DOS_COLOR_MAX) {
        return colors_palette_entry(colors_active(), conv_uint(color));
    }
    if (color != SWATCH_FIELD) {
        return dialog_color;
    }
    other = find_control(dialog, field);
    if (other == NULL) {
        return dialog_color;
    }
    if (other->type == CONTROL_COLOR) {
        return conv_uint(other->cursor) % GRID_CELLS;
    }
    text = other->session.line.text;
    number = strtol(text, &end, 10);
    if (end == text || *end != '\0' || number < 0 ||
        number > FIELD_COLOR_MAX) {
        return dialog_color;
    }

    return conv_uint(conv_int(number));
}


static void
draw_swatch(const struct dialog *dialog, const struct control *control,
            int x, int y)
{
    uint8_t role = colors_pair_role(swatch_color(dialog, control->color_fg,
                                                 control->field_fg, 1),
                                    swatch_color(dialog, control->color_bg,
                                                 control->field_bg, 0), 0);

    screen_fill(dialog->layer->surface, x, y, control->width, 1, ' ', role);
    screen_text(dialog->layer->surface, x, y, control->label, role);
}


/* A whole number in a field of a sample, or "fallback" when the field holds
 * none from "low" to "high". */
static int
sample_number(const struct dialog *dialog, const char *name, int low,
              int high, int fallback)
{
    char text[DIALOG_LABEL];
    char *end = NULL;
    long number;

    if (dialog_get_text(dialog, name, text, sizeof text) != 0) {
        return fallback;
    }
    number = strtol(text, &end, 10);
    if (end == text || *end != '\0' || number < low || number > high) {
        return fallback;
    }

    return conv_int(number);
}


/* The brace style which the field of a sample holds. */
static int
sample_style(const struct dialog *dialog, const char *name)
{
    char text[DIALOG_LABEL];
    int style;

    if (dialog_get_text(dialog, name, text, sizeof text) == 0) {
        for (style = 0; style < LANG_BRACE_STYLE_COUNT; style++) {
            if (strcmp(text, lang_brace_style_names[style]) == 0) {
                return style;
            }
        }
    }

    return LANG_BRACE_DEFAULT;
}


/* The class which a mark of the text of a sample stands for: comment, string,
 * character, keyword, number or preprocessor; a text is LANG_CLASS_COUNT. */
static size_t
sample_class(char mark)
{
    switch (mark) {
    case 'c':
        return LANG_CLASS_COMMENT;
    case 's':
        return LANG_CLASS_STRING;
    case 'h':
        return LANG_CLASS_CHARACTER;
    case 'k':
        return LANG_CLASS_KEYWORD;
    case 'n':
        return LANG_CLASS_NUMBER;
    case 'p':
        return LANG_CLASS_PREPROCESSOR;
    default:
        return LANG_CLASS_COUNT;
    }
}


/*
 * Draw a sample (item C174).  The lines are those of a template: ">" for the
 * steps of the indent, then the text, in which a backquote and a letter
 * (c, s, h, k, n, p or t) start a class of the colors, and two backquotes
 * are one backquote.  The brace style
 * moves the braces, the indent step and the tab interval make the white
 * space, and with tabs a tab is shown as ">" at its first cell.  The colors
 * are those of the fields, so the sample changes as they are typed in.
 */
static void
draw_sample(const struct dialog *dialog, const struct control *control,
            int x, int y)
{
    struct lang_brace_lines lines;
    uint8_t text_role = ROLE_TEXT;
    uint8_t mark_role = colors_mix_role(ROLE_DISABLED, ROLE_TEXT);
    int color[LANG_CLASS_COUNT];
    int style = sample_style(dialog, control->refs[0]);
    int indent = sample_number(dialog, control->refs[1], 1, 32, 4);
    int tab = sample_number(dialog, control->refs[2], 1, 32, 8);
    int use_tabs = sample_number(dialog, control->refs[3], 0, 1, 0);
    size_t row;
    size_t k;

    for (k = 0; k < LANG_CLASS_COUNT; k++) {
        color[k] = sample_number(dialog, control->refs[4 + k], 0, 255, -1);
    }
    screen_fill(dialog->layer->surface, x, y, control->width, control->height,
                ' ', text_role);
    lang_brace_apply(style, control->items, control->item_count, &lines);
    for (row = 0; row < lines.count && conv_uint_to_int(row) < control->height;
         row++) {
        const char *text = lines.line[row];
        uint8_t role = text_role;
        int steps = 0;
        int column;
        int at = y + conv_uint_to_int(row);

        while (*text == '>') {
            steps++;
            text++;
        }
        column = steps * indent;
        if (use_tabs != 0) {
            int tabs = column / tab;
            int cell = 0;

            while (cell < tabs) {
                if (cell * tab < control->width) {
                    screen_put_char(dialog->layer->surface, x + cell * tab,
                                    at, '>', mark_role, 0);
                }
                cell++;
            }
        }
        for (; *text != '\0'; text++) {
            if (*text == '`' && text[1] == '`') {
                /* Two backquotes stand for the character itself. */
                text++;
            } else if (*text == '`' && text[1] != '\0') {
                size_t class = sample_class(text[1]);

                role = class != LANG_CLASS_COUNT && color[class] >= 0 ?
                    colors_entry_on_role(conv_uint(color[class]), ROLE_TEXT) :
                    text_role;
                text++;
                continue;
            }
            if (column < control->width) {
                screen_put_char(dialog->layer->surface, x + column, at,
                                conv_uchar(*text), role, 0);
            }
            column++;
        }
    }
}


/* The field which Enter in a grid sets: the int or color field which has the
 * focus, else the one which had it last, or the first one. */
static int
grid_target(const struct dialog *dialog)
{
    int i;

    if (dialog->focus >= 0 && dialog->focus < dialog->count &&
        takes_color(&dialog->controls[dialog->focus]) != 0) {
        return dialog->focus;
    }
    if (dialog->grid_target >= 0 && dialog->grid_target < dialog->count &&
        takes_color(&dialog->controls[dialog->grid_target]) != 0) {
        return dialog->grid_target;
    }
    for (i = 0; i < dialog->count; i++) {
        if (takes_color(&dialog->controls[i]) != 0) {
            return i;
        }
    }

    return -1;
}


/* The number which an int or color field holds, or minus one if it holds no
 * color. */
static int
field_color(const struct control *edit)
{
    const char *text = edit->session.line.text;
    char *end = NULL;
    long number;

    if (edit->type == CONTROL_COLOR) {
        return edit->cursor;
    }
    number = strtol(text, &end, 10);
    if (end == text || *end != '\0' || number < 0 ||
        number >= GRID_CELLS) {
        return -1;
    }

    return conv_int(number);
}


/* The name of a field for the caption of a grid: the text of the label to
 * the left of it in its row, without the hot key mark, the range in
 * parentheses and the colon; the name of the field if there is no label. */
static void
field_caption(const struct dialog *dialog, int target, char *out, size_t size)
{
    const struct control *edit = &dialog->controls[target];
    const struct control *label = NULL;
    size_t used = 0;
    size_t i;
    int c;

    for (c = 0; c < dialog->count; c++) {
        const struct control *other = &dialog->controls[c];

        if (other->type == CONTROL_TEXT && other->y == edit->y &&
            other->x < edit->x && (label == NULL || other->x > label->x)) {
            label = other;
        }
    }
    if (label == NULL) {
        snprintf(out, size, "%s", edit->name);

        return;
    }
    for (i = 0; label->label[i] != '\0' && label->label[i] != '(' &&
         used + 1 < size; i++) {
        if (label->label[i] != '&') {
            out[used] = label->label[i];
            used++;
        }
    }
    while (used > 0 && (out[used - 1] == ' ' || out[used - 1] == ':')) {
        used--;
    }
    out[used] = '\0';
}


/* Draw a push button: the cells have the colors of the face and the label
 * (two blanks each side of it), and the control says what the front end is to
 * draw over them.  The state is told by the face, so that a front end which
 * draws only cells still shows it. */
static void
draw_button(const struct dialog *dialog, int index, int x, int y)
{
    const struct control *control = &dialog->controls[index];
    struct screen *surface = dialog->layer->surface;
    int focused = dialog->focus == index;
    int pressed = dialog->held == index && dialog->held_over != 0;
    unsigned int flags = 0;
    uint8_t role = ROLE_BUTTON;

    if (control->is_default != 0) {
        flags |= SCREEN_CTL_DEFAULT;
        role = colors_mix_role(ROLE_BUTTON, ROLE_BUTTON_DEFAULT);
    }
    if (focused != 0) {
        flags |= SCREEN_CTL_FOCUS;
        role = ROLE_BUTTON_FOCUS;
    }
    if (pressed != 0) {
        flags |= SCREEN_CTL_PRESSED;
        role = ROLE_BUTTON_PRESSED;
    }
    screen_fill(surface, x, y, control_width(control), 1, ' ', role);
    draw_label(surface, x + 2, y, control, role, 2);
    add_control(dialog, SCREEN_CTL_BUTTON, x, y, control_width(control), 1,
                flags, 0, 0);
}


/* Draw a color field: the patch of its color between brackets, which are in
 * the colors of the focus when the field has it or the grid which has the
 * focus sets it. */
static void
draw_color_field(const struct dialog *dialog, const struct control *control,
                 int x, int y, int focused)
{
    struct screen *surface = dialog->layer->surface;
    uint8_t role = focused != 0 ? LAYER_FOCUS : LAYER_TEXT;

    screen_put(surface, x, y, '[', role);
    screen_fill(surface, x + 1, y, control->width - 2, 1, ' ',
                table_cell(control->cursor));
    screen_put(surface, x + control->width - 1, y, ']', role);
    surface->grid_table = colors_active()->table;
    add_control(dialog, SCREEN_CTL_PATCH, x + 1, y, control->width - 2, 1,
                SCREEN_CTL_TABLE, control->cursor, 0);
}


/* Draw a grid: every entry of the color table as a cell of its own color,
 * the marks of the cursor (the row at the left, the column below, in the
 * colors of the focus when the grid has it), the number, and the field Enter sets. */
static void
draw_grid(const struct dialog *dialog, const struct control *control, int x,
          int y, int focused)
{
    struct screen *surface = dialog->layer->surface;
    uint8_t role = focused != 0 ? LAYER_FOCUS : LAYER_TEXT;
    int row = control->cursor / GRID_SIDE;
    int column = control->cursor % GRID_SIDE;
    int target = grid_target(dialog);
    char line[DIALOG_LABEL];
    char caption[DIALOG_LABEL];
    char name[40];
    uint8_t cursor_role = colors_role_on_entry(LAYER_TEXT,
                                               conv_uint(control->cursor));
    int shown;
    int i;

    for (i = 0; i < GRID_CELLS; i++) {
        screen_fill(surface, x + (i % GRID_SIDE) * GRID_CELL_WIDTH,
                    y + i / GRID_SIDE, GRID_CELL_WIDTH, 1, ' ', LAYER_TEXT);
    }
    screen_put(surface, x + column * GRID_CELL_WIDTH, y + row, '[',
               cursor_role);
    screen_put(surface, x + column * GRID_CELL_WIDTH + 1, y + row, ']',
               cursor_role);
    for (i = 0; i < GRID_SIDE; i++) {
        screen_put(surface, x - 1, y + i, i == row ? '>' : ' ', role);
    }
    screen_fill(surface, x, y + GRID_SIDE, GRID_WIDTH, 1, ' ', LAYER_TEXT);
    screen_fill(surface, x + column * GRID_CELL_WIDTH, y + GRID_SIDE,
                GRID_CELL_WIDTH, 1, '^', role);
    surface->grid_table = colors_active()->table;
    add_control(dialog, SCREEN_CTL_GRID, x, y, GRID_WIDTH, GRID_SIDE,
                focused != 0 ? SCREEN_CTL_FOCUS : 0, column, row);
    /* The color under the pointer, else the one under the cursor, is named:
     * with its X11 name when it has one, else as #rrggbb.  A color field
     * shows a color and no number, so the grid shows none then. */
    shown = dialog->hover_cell >= 0 ? dialog->hover_cell : control->cursor;
    name[0] = '\0';
    if (shown >= 0 && shown < GRID_CELLS) {
        colors_format_name(&colors_active()->table[shown], name, sizeof name);
    }
    if (target < 0 || dialog->controls[target].type != CONTROL_COLOR) {
        snprintf(line, sizeof line, "Color %d  %s", shown, name);
    } else {
        snprintf(line, sizeof line, "%s", name);
    }
    line[GRID_WIDTH] = '\0';
    screen_fill(surface, x, y + GRID_SIDE + 1, GRID_WIDTH, 1, ' ',
                LAYER_TEXT);
    screen_text(surface, x, y + GRID_SIDE + 1, line, LAYER_TEXT);
    screen_fill(surface, x, y + GRID_SIDE + 2, GRID_WIDTH, 1, ' ',
                LAYER_TEXT);
    if (target >= 0) {
        field_caption(dialog, target, caption, sizeof caption);
        snprintf(line, sizeof line, "Enter sets: %.*s",
                 GRID_WIDTH - 12, caption);
        screen_text(surface, x, y + GRID_SIDE + 2, line, LAYER_TEXT);
    }
}


/* The command of a defined control type for a kind of call, or "" for none. */
static const char *
type_command(const struct defined_type *type, enum dialog_call kind)
{
    switch (kind) {
    case DIALOG_CALL_DRAW:
        return type->draw;
    case DIALOG_CALL_KEY:
        return type->key;
    case DIALOG_CALL_CLICK:
        return type->click;
    case DIALOG_CALL_HOVER:
        return type->hover;
    case DIALOG_CALL_FOCUS:
        return type->focus;
    default:
        break;
    }

    return "";
}


/* Run the command of the type of a control, if the type has one and the
 * hooks are set, and return its result (zero when nothing ran).  The place (x
 * and y) is that of a click or a hover, and the key is the name of a key or
 * of the focused control (NULL for the other kinds). */
static int
call_custom(const struct dialog *dialog, const struct control *control,
            enum dialog_call kind, int x, int y, const char *key)
{
    const char *command = type_command(&control_types[control->custom],
                                       kind);

    if (hooks.call == NULL || command[0] == '\0') {
        return 0;
    }

    return hooks.call(hooks.context, dialog, command, kind, control->name, x,
                      y, key);
}


/* A control of a defined type draws nothing itself: its rectangle is cleared,
 * and its draw command paints it. */
static void
draw_custom(const struct dialog *dialog, const struct control *control, int x,
            int y)
{
    struct screen *surface = dialog->layer->surface;

    screen_fill(surface, x, y, control->width, control->height, ' ',
                LAYER_TEXT);
    call_custom(dialog, control, DIALOG_CALL_DRAW, 0, 0, NULL);
}


static void
draw_dialog(const struct dialog *dialog)
{
    struct screen *surface = dialog->layer->surface;
    int i;

    screen_controls_clear(surface);
    draw_frame(dialog);
    for (i = 0; i < dialog->count; i++) {
        const struct control *control = &dialog->controls[i];
        int x = control->x + LEFT_MARGIN;
        int y = control->y + TOP_MARGIN;
        int focused = dialog->focus == i;
        uint8_t role = focused != 0 ? LAYER_FOCUS : LAYER_TEXT;

        switch (control->type) {
        case CONTROL_TEXT:
            draw_label(surface, x, y, control, LAYER_TEXT,
                       1);
            break;
        case CONTROL_EDIT:
            draw_edit(dialog, i);
            break;
        case CONTROL_CHECK:
            screen_fill(surface, x, y, control_width(control), 1, ' ', role);
            screen_text(surface, x, y, control->checked != 0 ? "[x]" : "[ ]",
                        role);
            draw_label(surface, x + 4, y, control, role, 1);
            add_control(dialog, SCREEN_CTL_CHECK, x, y, 3, 1,
                        (focused != 0 ? SCREEN_CTL_FOCUS : 0) |
                        (control->checked != 0 ? SCREEN_CTL_CHECKED : 0), 0,
                        0);
            break;
        case CONTROL_RADIO:
            screen_fill(surface, x, y, control_width(control), 1, ' ', role);
            screen_text(surface, x, y, control->checked != 0 ? "(*)" : "( )",
                        role);
            draw_label(surface, x + 4, y, control, role, 1);
            add_control(dialog, SCREEN_CTL_RADIO, x, y, 3, 1,
                        (focused != 0 ? SCREEN_CTL_FOCUS : 0) |
                        (control->checked != 0 ? SCREEN_CTL_CHECKED : 0), 0,
                        0);
            break;
        case CONTROL_BUTTON:
            draw_button(dialog, i, x, y);
            break;
        case CONTROL_LIST:
            draw_list(dialog, i);
            break;
        case CONTROL_SWATCH:
            draw_swatch(dialog, control, x, y);
            break;
        case CONTROL_SAMPLE:
            draw_sample(dialog, control, x, y);
            break;
        case CONTROL_CUSTOM:
            draw_custom(dialog, control, x, y);
            break;
        case CONTROL_GRID:
            draw_grid(dialog, control, x, y, focused);
            break;
        case CONTROL_COLOR:
            draw_color_field(dialog, control, x, y, focused != 0 ||
                             (dialog->controls[dialog->focus].type ==
                              CONTROL_GRID && grid_target(dialog) == i));
            break;
        default:
            break;
        }
    }
    if (dialog->error[0] != '\0') {
        screen_text(surface, LEFT_MARGIN, dialog->height + TOP_MARGIN,
                    dialog->error,
                    colors_mix_role(LAYER_ERROR, LAYER_TEXT));
    }
}


/* The focus. */

static int
focusable(const struct control *control)
{
    if (control->type == CONTROL_CUSTOM) {
        return type_command(&control_types[control->custom],
                            DIALOG_CALL_FOCUS)[0] != '\0';
    }

    return control->type != CONTROL_TEXT && control->type != CONTROL_SWATCH &&
        control->type != CONTROL_SAMPLE;
}


/* A radio group has one place to stop: the button which is on. */
static int
tab_stop(const struct control *control)
{
    return focusable(control) != 0 &&
           (control->type != CONTROL_RADIO || control->checked != 0);
}


static void
focus_move(struct dialog *dialog, int direction)
{
    int i = dialog->focus;
    int tries;

    for (tries = 0; tries < dialog->count; tries++) {
        i += direction;
        if (i < 0) {
            i = dialog->count - 1;
        } else if (i >= dialog->count) {
            i = 0;
        }
        if (tab_stop(&dialog->controls[i]) != 0) {
            dialog->focus = i;

            return;
        }
    }
}


static void
radio_select(struct dialog *dialog, int index)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        struct control *other = &dialog->controls[i];

        if (other->type == CONTROL_RADIO &&
            strcmp(other->name, dialog->controls[index].name) == 0) {
            other->checked = i == index;
        }
    }
}


/* The next radio button of the group of the control, in the direction. */
static int
radio_neighbour(const struct dialog *dialog, int index, int direction)
{
    int i = index;
    int tries;

    for (tries = 0; tries < dialog->count; tries++) {
        i += direction;
        if (i < 0) {
            i = dialog->count - 1;
        } else if (i >= dialog->count) {
            i = 0;
        }
        if (dialog->controls[i].type == CONTROL_RADIO &&
            strcmp(dialog->controls[i].name,
                   dialog->controls[index].name) == 0) {
            return i;
        }
    }

    return index;
}


/* Finishing. */

static void
finish(struct dialog *dialog, int accepted, const char *button)
{
    dialog->done = 1;
    dialog->accepted = accepted;
    snprintf(dialog->button, sizeof dialog->button, "%s", button);
    if (dialog->layer != NULL) {
        dialog->layer->finished = 1;
    }
}


static void
cancel(struct dialog *dialog)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        if (dialog->controls[i].type == CONTROL_BUTTON &&
            dialog->controls[i].is_cancel != 0) {
            finish(dialog, 0, dialog->controls[i].name);

            return;
        }
    }
    finish(dialog, 0, "");
}


/* Whether a field holds a value which may be accepted; if not, the message
 * is set and the focus goes to the field. */
static int
validate(struct dialog *dialog)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *control = &dialog->controls[i];
        const char *text = control->session.line.text;

        if (control->type != CONTROL_EDIT) {
            continue;
        }
        if (control->kind == EDIT_INT && valid_integer(text, 0) == 0) {
            snprintf(dialog->error, sizeof dialog->error,
                     "Field %s needs a number.", control->name);
        } else if (control->kind == EDIT_NONBLANK &&
                   text[strspn(text, " ")] == '\0') {
            snprintf(dialog->error, sizeof dialog->error,
                     "Field %s needs text.", control->name);
        } else {
            continue;
        }
        dialog->focus = i;

        return 1;
    }

    return 0;
}


static void
press(struct dialog *dialog, int index)
{
    const struct control *control = &dialog->controls[index];

    if (control->is_cancel != 0) {
        finish(dialog, 0, control->name);
    } else if (validate(dialog) == 0) {
        finish(dialog, 1, control->name);
    }
}


/* The values. */

static void
list_show(struct control *control)
{
    int selected = control->selected;

    if (selected < 0) {
        return;
    }
    if (selected < control->top) {
        control->top = selected;
    }
    if (selected >= control->top + control->height) {
        control->top = selected - control->height + 1;
    }
}


static void
list_select(struct control *control, int index)
{
    if (control->items_n == 0) {
        return;
    }
    if (index < 0) {
        index = 0;
    }
    if (index >= control->items_n) {
        index = control->items_n - 1;
    }
    control->selected = index;
    list_show(control);
}


static void
list_scroll(struct control *control, int delta)
{
    int most = control->items_n - control->height;

    control->top += delta;
    if (control->top > most) {
        control->top = most;
    }
    if (control->top < 0) {
        control->top = 0;
    }
}


/* The item which starts with the letter, after the selected one (around). */
static int
find_letter(const struct control *control, const char *text)
{
    uint32_t wanted;
    int i;

    buffer_decode(text, strlen(text), 0, &wanted);
    wanted = layer_fold(wanted);
    for (i = 1; i <= control->items_n; i++) {
        int at = (control->selected + i) % control->items_n;
        uint32_t first;

        buffer_decode(control->items[at], strlen(control->items[at]), 0,
                      &first);
        if (layer_fold(first) == wanted) {
            return at;
        }
    }

    return -1;
}


static void
choice_select(struct control *control, int index)
{
    if (index >= 0 && index < control->items_n) {
        control->selected = index;
        choice_show(control);
    }
}


static void
popup_done(void *context, struct menu *menu)
{
    struct dialog *dialog = context;
    size_t pick = conv_size(menu_result(menu));

    if (pick > 0 && dialog->popup_control >= 0) {
        struct control *control = &dialog->controls[dialog->popup_control];

        if (control->kind == EDIT_CHOICE) {
            choice_select(control, menu_result(menu) - 1);
        } else if (control->session.choices.count >= pick) {
            prompt_session_choose(&control->session,
                                  control->session.choices.items[pick - 1]);
        }
    }
    draw_dialog(dialog);
}


/* Show a menu of the choices below the field. */
static void
open_popup(struct dialog *dialog, int index)
{
    struct control *control = &dialog->controls[index];
    struct layer_stack *stack = dialog->layer->stack;
    int rc;

    close_popup(dialog);
    if (stack == NULL) {
        return;
    }
    if (control->kind == EDIT_CHOICE) {
        rc = menu_def_from_strings(control->items, control->item_count,
                                   &dialog->popup_def);
    } else {
        rc = menu_def_from_strings(control->session.choices.items,
                                   control->session.choices.count,
                                   &dialog->popup_def);
    }
    if (rc != 0) {
        return;
    }
    dialog->popup = menu_new(&dialog->popup_def, "", dialog->columns,
                             dialog->rows,
                             dialog->layer->x + LEFT_MARGIN + control->x,
                             dialog->layer->y + TOP_MARGIN + control->y + 1);
    if (dialog->popup == NULL) {
        menu_def_free(&dialog->popup_def);

        return;
    }
    dialog->popup_control = index;
    menu_set_done(dialog->popup, popup_done, dialog);
    layer_stack_push(stack, menu_layer(dialog->popup));
}


/* The keys of a control. */

static void
edit_key(struct dialog *dialog, int index, const struct layer_event *event)
{
    struct control *control = &dialog->controls[index];
    struct prompt_line *line = &control->session.line;
    char saved[PROMPT_MAX];
    size_t cursor = line->cursor;

    if (control->kind == EDIT_CHOICE) {
        if (layer_key_is(event->name, "Up") != 0) {
            choice_select(control, control->selected - 1);
        } else if (layer_key_is(event->name, "Down") != 0) {
            choice_select(control, control->selected + 1);
        } else if (strcmp(event->name, "space") == 0) {
            choice_select(control, (control->selected + 1) %
                          control->items_n);
        } else if (strcmp(event->name, "Alt-Down") == 0) {
            open_popup(dialog, index);
        } else if ((event->mods & (MOD_CTRL | MOD_ALT)) == 0 &&
                   event->text[0] > ' ' && control->items_n > 0) {
            choice_select(control, find_letter(control, event->text));
        }

        return;
    }
    memcpy(saved, line->text, sizeof saved);
    prompt_session_key(&control->session, event->name, event->text);
    if (control->session.want_menu != 0) {
        open_popup(dialog, index);
    }
    if (control->kind == EDIT_INT && valid_integer(line->text, 1) == 0) {
        prompt_start(line, saved);
        line->cursor = cursor;
    }
}


/* Whether the item starts with the text, letters of both in the same case. */
static int
item_starts_with(const char *item, const char *text)
{
    size_t item_length = strlen(item);
    size_t text_length = strlen(text);
    size_t at = 0;
    size_t used = 0;

    while (used < text_length) {
        uint32_t wanted;
        uint32_t found;

        if (at >= item_length) {
            return 0;
        }
        buffer_decode(text, text_length, used, &wanted);
        buffer_decode(item, item_length, at, &found);
        if (layer_fold(wanted) != layer_fold(found)) {
            return 0;
        }
        used += buffer_char_length(text, text_length, used);
        at += buffer_char_length(item, item_length, at);
    }

    return 1;
}


/* Select the first item, from the selected one on and around, which starts
 * with what was typed.  Returns whether there is one. */
static int
list_find_prefix(struct control *control)
{
    int i;

    for (i = 0; i < control->items_n; i++) {
        int at = (control->selected + i) % control->items_n;

        if (item_starts_with(control->items[at], control->prefix) != 0) {
            list_select(control, at);

            return 1;
        }
    }

    return 0;
}


/* A character typed in a list box goes on what was typed before and the
 * list goes to the first item which starts with all of it; a character
 * which no item can follow is not taken.  Backspace takes the last one
 * back. */
static void
list_type(struct control *control, const char *text)
{
    size_t length = strlen(control->prefix);

    if (control->items_n == 0 ||
        length + strlen(text) >= sizeof control->prefix) {
        return;
    }
    strcpy(control->prefix + length, text);
    if (list_find_prefix(control) == 0) {
        control->prefix[length] = '\0';
    }
}


static void
list_untype(struct control *control)
{
    size_t length = strlen(control->prefix);

    while (length > 0) {
        length--;
        if ((control->prefix[length] & 0xc0) != 0x80) {
            break;
        }
    }
    control->prefix[length] = '\0';
}


static void
list_key(struct control *control, const struct layer_event *event,
         const char *name)
{
    int page = control->height - 1;
    int typed = (event->mods & (MOD_CTRL | MOD_ALT)) == 0 &&
                event->text[0] >= ' ' && event->text[0] != '\x7f' &&
                (event->text[0] != ' ' || control->prefix[0] != '\0');

    if (typed != 0) {
        list_type(control, event->text);

        return;
    }
    if (strcmp(name, "Backspace") == 0) {
        list_untype(control);

        return;
    }
    control->prefix[0] = '\0';
    if (layer_key_is(name, "Up") != 0) {
        list_select(control, control->selected - 1);
    } else if (layer_key_is(name, "Down") != 0) {
        list_select(control, control->selected + 1);
    } else if (layer_key_is(name, "PgUp") != 0) {
        list_select(control, control->selected - page);
    } else if (layer_key_is(name, "PgDn") != 0) {
        list_select(control, control->selected + page);
    } else if (layer_key_is(name, "Home") != 0) {
        list_select(control, 0);
    } else if (layer_key_is(name, "End") != 0) {
        list_select(control, control->items_n - 1);
    }
}


/* Go to the control with the hot key, and use it. */
static void
use_hot_key(struct dialog *dialog, uint32_t code)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        struct control *control = &dialog->controls[i];

        if (control->hot != code || code == 0) {
            continue;
        }
        switch (control->type) {
        case CONTROL_TEXT:
        {
            int j;

            for (j = i + 1; j < dialog->count; j++) {
                if (tab_stop(&dialog->controls[j]) != 0) {
                    dialog->focus = j;
                    break;
                }
            }
            break;
        }
        case CONTROL_CUSTOM:
            break;
        case CONTROL_CHECK:
            dialog->focus = i;
            control->checked = control->checked == 0;
            break;
        case CONTROL_RADIO:
            dialog->focus = i;
            radio_select(dialog, i);
            break;
        case CONTROL_BUTTON:
            dialog->focus = i;
            press(dialog, i);
            break;
        case CONTROL_EDIT:
        case CONTROL_LIST:
        case CONTROL_COLOR:
            dialog->focus = i;
            break;
        case CONTROL_SAMPLE:
        case CONTROL_SWATCH:
            break;
        case CONTROL_GRID:
            dialog->focus = i;
            break;
        default:
            break;
        }

        return;
    }
}


/* Enter in a grid: the color of the cursor is the number of the field.  The
 * field stays the one which the grid sets; another one is chosen by the
 * person. */
static void
grid_apply(struct dialog *dialog, int index)
{
    struct control *grid = &dialog->controls[index];
    int target = grid_target(dialog);
    char text[16];

    if (target < 0) {
        return;
    }
    if (dialog->controls[target].type == CONTROL_COLOR) {
        dialog->controls[target].cursor = grid->cursor;
    } else {
        snprintf(text, sizeof text, "%d", grid->cursor);
        prompt_start(&dialog->controls[target].session.line, text);
        dialog->controls[target].scroll = 0;
    }
    dialog->grid_target = target;
}


/* The pointer is at (x, y) of the dialog: when it is over a cell of the
 * grid, the cell is named under the grid; else the cursor's color is. */
static void
hover_grid(struct dialog *dialog, int x, int y)
{
    int cell = -1;
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *grid = &dialog->controls[i];

        if (grid->type == CONTROL_GRID && x >= grid->x &&
            x < grid->x + GRID_WIDTH && y >= grid->y &&
            y < grid->y + GRID_SIDE) {
            cell = (y - grid->y) * GRID_SIDE + (x - grid->x) /
                GRID_CELL_WIDTH;
        }
    }
    if (cell != dialog->hover_cell) {
        dialog->hover_cell = cell;
        draw_dialog(dialog);
    }
}


/* A click on the grid: the cursor goes to the cell.  A click does not take
 * or move the focus.  When an int or color field has the focus the cell is its
 * answer; when the grid has it the cell is the answer of the field it sets;
 * with the focus on a button or another control nothing is set. */
static void
grid_click(struct dialog *dialog, int index, int x, int y)
{
    struct control *grid = &dialog->controls[index];
    const struct control *held = &dialog->controls[dialog->focus];

    if (x < grid->x || x >= grid->x + GRID_WIDTH || y < grid->y ||
        y >= grid->y + GRID_SIDE) {
        return;
    }
    grid->cursor = (y - grid->y) * GRID_SIDE + (x - grid->x) /
        GRID_CELL_WIDTH;
    if (takes_color(held) != 0) {
        dialog->grid_target = dialog->focus;
        grid_apply(dialog, index);
    } else if (dialog->focus == index) {
        grid_apply(dialog, index);
    }
}


/* The cursor of a grid after a key: the arrows move by one cell or one row,
 * Home and End go to the ends of the row, PgUp and PgDn by four rows, and
 * Ctrl-Home and Ctrl-End to the first and the last color. */
static void
grid_key(struct control *control, const char *name)
{
    int row = control->cursor / GRID_SIDE;
    int column = control->cursor % GRID_SIDE;

    if (layer_key_is(name, "Left") != 0 && column > 0) {
        control->cursor--;
    } else if (layer_key_is(name, "Right") != 0 && column < GRID_SIDE - 1) {
        control->cursor++;
    } else if (layer_key_is(name, "Up") != 0 && row > 0) {
        control->cursor -= GRID_SIDE;
    } else if (layer_key_is(name, "Down") != 0 && row < GRID_SIDE - 1) {
        control->cursor += GRID_SIDE;
    } else if (layer_key_is(name, "PgUp") != 0) {
        control->cursor = row >= 4 ? control->cursor - 4 * GRID_SIDE :
            column;
    } else if (layer_key_is(name, "PgDn") != 0) {
        control->cursor = row < GRID_SIDE - 4 ?
            control->cursor + 4 * GRID_SIDE :
            (GRID_SIDE - 1) * GRID_SIDE + column;
    } else if (strcmp(name, "Ctrl-Home") == 0) {
        control->cursor = 0;
    } else if (strcmp(name, "Ctrl-End") == 0) {
        control->cursor = GRID_CELLS - 1;
    } else if (layer_key_is(name, "Home") != 0) {
        control->cursor = row * GRID_SIDE;
    } else if (layer_key_is(name, "End") != 0) {
        control->cursor = row * GRID_SIDE + GRID_SIDE - 1;
    }
}


/* The kind of a control in a focus call: 1 for a color field, 2 for an int
 * field and 0 for any other control. */
static int
field_kind(const struct control *control)
{
    if (control->type == CONTROL_COLOR) {
        return 1;
    }
    if (control->type == CONTROL_EDIT && control->kind == EDIT_INT) {
        return 2;
    }

    return 0;
}


/* Tell every control of a defined type which control has the focus now. */
static void
focus_custom(const struct dialog *dialog)
{
    const struct control *now = &dialog->controls[dialog->focus];
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *control = &dialog->controls[i];

        if (control->type == CONTROL_CUSTOM) {
            call_custom(dialog, control, DIALOG_CALL_FOCUS, field_kind(now),
                        0, now->name);
        }
    }
}


/* The focus moved from "old": an int or color field which has it is the one
 * which a grid sets, a color field puts the cursor of the grid on its color,
 * and a grid which gets the focus puts its cursor on the color of the field
 * which it sets (when the field holds one). */
static void
focus_changed(struct dialog *dialog, int old)
{
    struct control *now;
    int target;
    int color;

    if (old == dialog->focus || dialog->focus < 0 ||
        dialog->focus >= dialog->count) {
        return;
    }
    now = &dialog->controls[dialog->focus];
    /* A field which had the focus without having come to it by this way (the
     * first of a run) is remembered as it is left. */
    if (old >= 0 && old < dialog->count &&
        takes_color(&dialog->controls[old]) != 0) {
        dialog->grid_target = old;
    }
    if (takes_color(now) != 0) {
        dialog->grid_target = dialog->focus;
        /* The grid shows which color the field holds. */
        for (target = 0; target < dialog->count; target++) {
            color = field_color(now);
            if (dialog->controls[target].type == CONTROL_GRID && color >= 0 &&
                now->type == CONTROL_COLOR) {
                dialog->controls[target].cursor = color;
            }
        }
    } else if (now->type == CONTROL_GRID) {
        target = grid_target(dialog);
        color = target >= 0 ? field_color(&dialog->controls[target]) : -1;
        if (color >= 0) {
            now->cursor = color;
        }
    }
    focus_custom(dialog);
}


/* Tab and Shift-Tab in a grid which sets a color field go to the control
 * after and before that field, so that the next item can be chosen. */
static void
leave_grid(struct dialog *dialog)
{
    int target;

    if (dialog->controls[dialog->focus].type != CONTROL_GRID) {
        return;
    }
    target = grid_target(dialog);
    if (target >= 0 && dialog->controls[target].type == CONTROL_COLOR) {
        dialog->focus = target;
    }
}


/* The field which the label at the place names: the first int or color field
 * to the right of it in its row, or -1. */
static int
labelled_field(const struct dialog *dialog, int x, int y)
{
    int i;
    int j;

    for (i = 0; i < dialog->count; i++) {
        const struct control *label = &dialog->controls[i];

        if (label->type != CONTROL_TEXT || label->y != y || x < label->x ||
            x >= label->x + control_width(label)) {
            continue;
        }
        for (j = i + 1; j < dialog->count; j++) {
            const struct control *field = &dialog->controls[j];

            if (takes_color(field) != 0 && field->y == y &&
                field->x > label->x) {
                return j;
            }
        }
    }

    return -1;
}


/* Give the focus to the first grid or defined control, if the dialog has
 * one. */
static void
focus_grid(struct dialog *dialog)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        if (dialog->controls[i].type == CONTROL_GRID ||
            (dialog->controls[i].type == CONTROL_CUSTOM &&
             focusable(&dialog->controls[i]) != 0)) {
            dialog->focus = i;

            return;
        }
    }
}


static void
enter_key(struct dialog *dialog)
{
    int i;

    if (dialog->controls[dialog->focus].type == CONTROL_BUTTON) {
        press(dialog, dialog->focus);

        return;
    }
    if (dialog->controls[dialog->focus].type == CONTROL_GRID) {
        grid_apply(dialog, dialog->focus);

        return;
    }
    for (i = 0; i < dialog->count; i++) {
        if (dialog->controls[i].type == CONTROL_BUTTON &&
            dialog->controls[i].is_default != 0) {
            press(dialog, i);

            return;
        }
    }
}


/* A file field completes with Tab; with nothing before the cursor, or with
 * nothing to complete, Tab moves on. */
static int
tab_in_file_field(struct dialog *dialog, const struct layer_event *event)
{
    struct control *control = &dialog->controls[dialog->focus];
    char before[PROMPT_MAX];

    if (control->type != CONTROL_EDIT || control->kind != EDIT_FILE ||
        control->session.line.cursor == 0) {
        return 0;
    }
    memcpy(before, control->session.line.text, sizeof before);
    prompt_session_key(&control->session, event->name, event->text);
    if (control->session.want_menu != 0) {
        open_popup(dialog, dialog->focus);

        return 1;
    }

    return control->session.tabbed != 0 ||
           strcmp(before, control->session.line.text) != 0;
}


/* A person who keeps the Alt key down after Alt-B goes on with Alt-Down,
 * Alt-Enter and so on: for a list box, and for Enter, the keys which move or
 * choose are taken as the same keys without Alt. */
static const char *
without_alt(const struct control *control, const char *name)
{
    static const char *const moves[] = {
        "Up", "Down", "PgUp", "PgDn", "Home", "End"
    };
    size_t i;

    if (strncmp(name, "Alt-", 4) != 0) {
        return name;
    }
    if (layer_key_is(name + 4, "Enter") != 0) {
        return name + 4;
    }
    for (i = 0; i < sizeof moves / sizeof moves[0]; i++) {
        if (control->type == CONTROL_LIST &&
            layer_key_is(name + 4, moves[i]) != 0) {
            return name + 4;
        }
    }

    return name;
}


static void
dialog_key(struct layer *layer, const struct layer_event *event)
{
    struct dialog *dialog = layer->data;
    const char *name = event->name;
    struct control *control;
    int old_focus;

    if (dialog->done != 0) {
        return;
    }
    dialog->error[0] = '\0';
    if (strcmp(name, "Esc") == 0) {
        cancel(dialog);

        return;
    }
    if (dialog->count == 0) {
        return;
    }
    old_focus = dialog->focus;
    control = &dialog->controls[dialog->focus];
    name = without_alt(control, name);
    if (strcmp(name, "Shift-Tab") == 0 || strcmp(name, "Tab") == 0) {
        control->prefix[0] = '\0';
    }
    if (control->type == CONTROL_CUSTOM &&
        call_custom(dialog, control, DIALOG_CALL_KEY, 0, 0, name) != 0) {
        focus_changed(dialog, old_focus);
        roles_follow(dialog);
        if (dialog->done == 0) {
            draw_dialog(dialog);
        }

        return;
    }
    if (strcmp(name, "Shift-Tab") == 0) {
        leave_grid(dialog);
        focus_move(dialog, -1);
    } else if (strcmp(name, "Tab") == 0) {
        leave_grid(dialog);
        if (tab_in_file_field(dialog, event) == 0) {
            focus_move(dialog, 1);
        }
    } else if (layer_key_is(name, "Enter") != 0) {
        enter_key(dialog);
    } else if (strncmp(name, "Alt-", 4) == 0 &&
               strcmp(name, "Alt-Down") != 0) {
        uint32_t code;

        buffer_decode(name + 4, strlen(name + 4), 0, &code);
        use_hot_key(dialog, layer_fold(code));
    } else {
        switch (control->type) {
        case CONTROL_TEXT:
            break;
        case CONTROL_EDIT:
            if (control->kind == EDIT_INT && layer_key_is(name, "Up") != 0) {
                control->prefix[0] = '\0';
                focus_move(dialog, -1);
            } else if (control->kind == EDIT_INT &&
                       layer_key_is(name, "Down") != 0) {
                control->prefix[0] = '\0';
                focus_move(dialog, 1);
            } else {
                edit_key(dialog, dialog->focus, event);
            }
            break;
        case CONTROL_CHECK:
            if (strcmp(name, "space") == 0) {
                control->checked = control->checked == 0;
            }
            break;
        case CONTROL_RADIO:
            if (strcmp(name, "space") == 0) {
                radio_select(dialog, dialog->focus);
            } else if (layer_key_is(name, "Up") != 0 ||
                       layer_key_is(name, "Left") != 0 ||
                       layer_key_is(name, "Down") != 0 ||
                       layer_key_is(name, "Right") != 0) {
                int back = layer_key_is(name, "Up") != 0 ||
                           layer_key_is(name, "Left") != 0;
                int next = radio_neighbour(dialog, dialog->focus,
                                           back != 0 ? -1 : 1);

                radio_select(dialog, next);
                dialog->focus = next;
            }
            break;
        case CONTROL_BUTTON:
            if (strcmp(name, "space") == 0) {
                press(dialog, dialog->focus);
            } else if (layer_key_is(name, "Up") != 0 ||
                       layer_key_is(name, "Left") != 0) {
                focus_move(dialog, -1);
            } else if (layer_key_is(name, "Down") != 0 ||
                       layer_key_is(name, "Right") != 0) {
                focus_move(dialog, 1);
            }
            break;
        case CONTROL_LIST:
            list_key(control, event, name);
            break;
        case CONTROL_GRID:
            if (strcmp(name, "space") == 0) {
                grid_apply(dialog, dialog->focus);
            } else {
                grid_key(control, name);
            }
            break;
        case CONTROL_SAMPLE:
        case CONTROL_SWATCH:
            break;
        case CONTROL_CUSTOM:
            break;
        case CONTROL_COLOR:
            if (strcmp(name, "space") == 0) {
                focus_grid(dialog);
            } else if (layer_key_is(name, "Up") != 0 ||
                       layer_key_is(name, "Left") != 0) {
                focus_move(dialog, -1);
            } else if (layer_key_is(name, "Down") != 0 ||
                       layer_key_is(name, "Right") != 0) {
                focus_move(dialog, 1);
            }
            break;
        default:
            break;
        }
    }
    focus_changed(dialog, old_focus);
    roles_follow(dialog);
    if (dialog->done == 0) {
        draw_dialog(dialog);
    }
}


/* The mouse. */

/* The control at the place of the layer (in interior cells), or minus one. */
static int
hit_test(const struct dialog *dialog, int x, int y)
{
    int i;

    for (i = dialog->count - 1; i >= 0; i--) {
        const struct control *control = &dialog->controls[i];

        if (control->type != CONTROL_TEXT &&
            control->type != CONTROL_SAMPLE &&
            (control->type != CONTROL_SWATCH || control->pressable != 0) &&
            x >= control->x &&
            x < control->x + control_width(control) && y >= control->y &&
            y < control->y + control_height(control)) {
            return i;
        }
    }

    return -1;
}


/* The pointer came to a cell at (x, y) of the dialog.  Every control of a
 * defined type gets its hover command, with the place counted from its top
 * left corner (the place may lie outside the control), and the dialog is
 * drawn again when there is one. */
static void
hover_custom(struct dialog *dialog, int x, int y)
{
    int any = 0;
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *control = &dialog->controls[i];

        if (control->type == CONTROL_CUSTOM) {
            call_custom(dialog, control, DIALOG_CALL_HOVER, x - control->x,
                        y - control->y, NULL);
            any = 1;
        }
    }
    if (any != 0 && dialog->done == 0) {
        draw_dialog(dialog);
    }
}


/* A press on the scroll bar of a list box. */
static void
bar_press(struct dialog *dialog, int index, int row)
{
    struct control *control = &dialog->controls[index];
    int track = control->height - 2;
    int most = control->items_n - control->height;
    int thumb = 0;

    if (most > 0 && track > 1) {
        thumb = control->top * (track - 1) / most;
    }
    if (row == 0) {
        list_scroll(control, -1);
    } else if (row == control->height - 1) {
        list_scroll(control, 1);
    } else if (row - 1 < thumb) {
        list_scroll(control, -control->height);
    } else if (row - 1 > thumb) {
        list_scroll(control, control->height);
    } else {
        dialog->drag = index;
    }
}


/* Drag the thumb of a scroll bar to the row. */
static void
bar_drag(struct dialog *dialog, int row)
{
    struct control *control = &dialog->controls[dialog->drag];
    int track = control->height - 2;
    int most = control->items_n - control->height;
    int place = row - 1;

    if (most <= 0 || track < 2) {
        return;
    }
    if (place < 0) {
        place = 0;
    }
    if (place > track - 1) {
        place = track - 1;
    }
    control->top = (place * most + (track - 1) / 2) / (track - 1);
    list_scroll(control, 0);
}


static void
dialog_mouse(struct layer *layer, const struct layer_event *event)
{
    struct dialog *dialog = layer->data;
    int x = event->column - layer->x - LEFT_MARGIN;
    int y = event->row - layer->y - TOP_MARGIN;
    int hit;
    int old_focus = dialog->focus;

    if (dialog->done != 0) {
        return;
    }
    if (event->action == LAYER_RELEASE) {
        int held = dialog->held;

        dialog->drag = -1;
        dialog->held = -1;
        if (held >= 0 && event->button == 1) {
            /* A button acts when the mouse is let go on it. */
            if (hit_test(dialog, x, y) == held) {
                press(dialog, held);
            }
            if (dialog->done == 0) {
                draw_dialog(dialog);
            }
        }

        return;
    }
    if (event->action == LAYER_HOVER) {
        hover_grid(dialog, x, y);
        hover_custom(dialog, x, y);

        return;
    }
    if (event->action == LAYER_MOVE) {
        if (dialog->drag >= 0) {
            bar_drag(dialog, y - dialog->controls[dialog->drag].y);
            draw_dialog(dialog);
        } else if (dialog->held >= 0) {
            int over = hit_test(dialog, x, y) == dialog->held;

            if (over != dialog->held_over) {
                dialog->held_over = over;
                draw_dialog(dialog);
            }
        }

        return;
    }
    dialog->error[0] = '\0';
    hit = hit_test(dialog, x, y);
    if (event->button == 4 || event->button == 5) {
        if (mouse_wheel_enabled() != 0 && hit >= 0 &&
            dialog->controls[hit].type == CONTROL_LIST) {
            list_scroll(&dialog->controls[hit],
                        event->button == 4 ? -mouse_wheel_lines() :
                        mouse_wheel_lines());
        }
    } else if (event->button == 1 && hit < 0 &&
               labelled_field(dialog, x, y) >= 0) {
        dialog->focus = labelled_field(dialog, x, y);
    } else if (event->button == 1 && hit >= 0) {
        struct control *control = &dialog->controls[hit];

        /* A swatch ends the dialog at once and leaves the focus where it
         * was, so that the macro can tell which field is being answered. */
        if (control->type != CONTROL_SWATCH &&
            control->type != CONTROL_GRID &&
            control->type != CONTROL_CUSTOM) {
            dialog->focus = hit;
        }
        switch (control->type) {
        case CONTROL_TEXT:
            break;
        case CONTROL_SAMPLE:
            break;
        case CONTROL_SWATCH:
            finish(dialog, 1, control->name);
            break;
        case CONTROL_GRID:
            grid_click(dialog, hit, x, y);
            break;
        case CONTROL_CUSTOM:
            call_custom(dialog, control, DIALOG_CALL_CLICK,
                        x - control->x, y - control->y, NULL);
            break;
        case CONTROL_EDIT:
            if (control->kind == EDIT_CHOICE) {
                open_popup(dialog, hit);
            } else {
                control->session.select_all = 0;
                prompt_line_place(&control->session.line,
                                  control->scroll + x - control->x);
            }
            break;
        case CONTROL_CHECK:
            control->checked = control->checked == 0;
            break;
        case CONTROL_RADIO:
            radio_select(dialog, hit);
            break;
        case CONTROL_COLOR:
            /* The click gave it the focus; the grid then sets it. */
            break;
        case CONTROL_BUTTON:
            dialog->held = hit;
            dialog->held_over = 1;
            break;
        case CONTROL_LIST:
            if (x == control->x + control->width - 1) {
                bar_press(dialog, hit, y - control->y);
            } else if (control->top + y - control->y < control->items_n) {
                control->prefix[0] = '\0';
                list_select(control, control->top + y - control->y);
                if (event->clicks >= 2) {
                    enter_key(dialog);
                }
            }
            break;
        default:
            break;
        }
    }
    focus_changed(dialog, old_focus);
    roles_follow(dialog);
    if (dialog->done == 0) {
        draw_dialog(dialog);
    }
}


static void
dialog_close(struct layer *layer)
{
    cancel(layer->data);
}


/* The interface. */

struct layer *
dialog_open(struct dialog *dialog, int columns, int rows)
{
    int width = dialog->width + 2 * LEFT_MARGIN;
    int height = dialog->height + 2 * TOP_MARGIN + 1;
    int x = (columns - width) / 2;
    int y = (rows - height) / 2;
    int i;

    close_popup(dialog);
    layer_free(dialog->layer);
    dialog->layer = layer_new(x > 0 ? x : 0, y > 0 ? y : 0, width, height,
                              &dialog_ops, dialog);
    if (dialog->layer == NULL) {
        return NULL;
    }
    dialog->columns = columns;
    dialog->rows = rows;
    dialog->done = 0;
    dialog->accepted = 0;
    dialog->button[0] = '\0';
    dialog->error[0] = '\0';
    dialog->drag = -1;
    dialog->held = -1;
    dialog->held_over = 0;
    dialog->hover_cell = -1;
    dialog->layer->hover = 1;
    dialog->focus = 0;
    for (i = 0; i < dialog->count; i++) {
        if (tab_stop(&dialog->controls[i]) != 0) {
            dialog->focus = i;
            break;
        }
    }
    if (dialog->start_focus >= 0 && dialog->start_focus < dialog->count) {
        dialog->focus = dialog->start_focus;
    }
    dialog->start_focus = -1;
    roles_follow(dialog);
    draw_dialog(dialog);

    return dialog->layer;
}


int
dialog_done(const struct dialog *dialog)
{
    return dialog->done;
}


int
dialog_accepted(const struct dialog *dialog)
{
    return dialog->accepted;
}


const char *
dialog_button(const struct dialog *dialog)
{
    return dialog->button;
}


/* The place of the radio button which is on, counting from 1 in the group. */
static int
radio_number(const struct dialog *dialog, const struct control *group)
{
    int number = 0;
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *other = &dialog->controls[i];

        if (other->type == CONTROL_RADIO &&
            strcmp(other->name, group->name) == 0) {
            number++;
            if (other->checked != 0) {
                return number;
            }
        }
    }

    return 0;
}


static const struct control *
radio_on(const struct dialog *dialog, const struct control *group)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *other = &dialog->controls[i];

        if (other->type == CONTROL_RADIO &&
            strcmp(other->name, group->name) == 0 && other->checked != 0) {
            return other;
        }
    }

    return group;
}


int
dialog_get_text(const struct dialog *dialog, const char *name, char *text,
                size_t size)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return 1;
    }
    switch (control->type) {
    case CONTROL_EDIT:
        snprintf(text, size, "%s", control->session.line.text);
        break;
    case CONTROL_CHECK:
        snprintf(text, size, "%d", control->checked != 0);
        break;
    case CONTROL_RADIO:
        snprintf(text, size, "%s", radio_on(dialog, control)->value);
        break;
    case CONTROL_LIST:
        snprintf(text, size, "%s", control->selected >= 0 ?
                 control->items[control->selected] : "");
        break;
    case CONTROL_TEXT:
    case CONTROL_BUTTON:
    case CONTROL_SAMPLE:
    case CONTROL_SWATCH:
    case CONTROL_GRID:
    case CONTROL_CUSTOM:
        return 1;
    case CONTROL_COLOR:
        snprintf(text, size, "%d", control->cursor);
        break;
    default:
        break;
    }

    return 0;
}


int
dialog_get_int(const struct dialog *dialog, const char *name, int64_t *value)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return 1;
    }
    switch (control->type) {
    case CONTROL_EDIT:
        if (control->kind == EDIT_CHOICE) {
            *value = control->selected + 1;
        } else {
            *value = strtoll(control->session.line.text, NULL, 10);
        }
        break;
    case CONTROL_CHECK:
        *value = control->checked != 0;
        break;
    case CONTROL_RADIO:
        *value = radio_number(dialog, control);
        break;
    case CONTROL_LIST:
        *value = control->selected + 1;
        break;
    case CONTROL_GRID:
    case CONTROL_COLOR:
        *value = control->cursor;
        break;
    case CONTROL_TEXT:
    case CONTROL_BUTTON:
    case CONTROL_SAMPLE:
    case CONTROL_SWATCH:
    case CONTROL_CUSTOM:
        return 1;
    default:
        break;
    }

    return 0;
}


static int
set_text(struct dialog *dialog, const char *name, const char *text)
{
    struct control *control = find_control(dialog, name);
    int i;

    if (control == NULL) {
        return 1;
    }
    switch (control->type) {
    case CONTROL_EDIT:
        if (control->kind == EDIT_CHOICE) {
            for (i = 0; i < control->items_n; i++) {
                if (strcmp(control->items[i], text) == 0) {
                    choice_select(control, i);

                    return 0;
                }
            }

            return 1;
        }
        if (control->kind == EDIT_INT && valid_integer(text, 0) == 0 &&
            text[0] != '\0') {
            return 1;
        }
        prompt_start(&control->session.line, text);
        control->session.select_all = 0;
        control->scroll = 0;

        return 0;
    case CONTROL_CHECK:
        if (strcmp(text, "0") != 0 && strcmp(text, "1") != 0) {
            return 1;
        }
        control->checked = text[0] == '1';

        return 0;
    case CONTROL_RADIO:
        for (i = 0; i < dialog->count; i++) {
            if (dialog->controls[i].type == CONTROL_RADIO &&
                strcmp(dialog->controls[i].name, name) == 0 &&
                strcmp(dialog->controls[i].value, text) == 0) {
                radio_select(dialog, i);

                return 0;
            }
        }

        return 1;
    case CONTROL_LIST:
        for (i = 0; i < control->items_n; i++) {
            if (strcmp(control->items[i], text) == 0) {
                list_select(control, i);

                return 0;
            }
        }

        return 1;
    case CONTROL_TEXT:
    case CONTROL_BUTTON:
    case CONTROL_SAMPLE:
    case CONTROL_SWATCH:
    case CONTROL_GRID:
    case CONTROL_CUSTOM:
        break;
    case CONTROL_COLOR:
    {
        char *end = NULL;
        long number = strtol(text, &end, 10);

        if (end == text || *end != '\0' || number < 0 ||
            number >= GRID_CELLS) {
            return 1;
        }
        control->cursor = conv_int(number);

        return 0;
    }
    default:
        break;
    }

    return 1;
}


static int
set_int(struct dialog *dialog, const char *name, int64_t value)
{
    struct control *control = find_control(dialog, name);
    char text[32];
    int i;
    int number = 0;

    if (control == NULL) {
        return 1;
    }
    switch (control->type) {
    case CONTROL_EDIT:
        if (control->kind == EDIT_CHOICE) {
            for (i = 0; i < control->items_n; i++) {
                if (i + 1 == value) {
                    choice_select(control, i);

                    return 0;
                }
            }

            return 1;
        }
        snprintf(text, sizeof text, "%" PRId64, value);
        if (control->kind == EDIT_INT && valid_integer(text, 0) == 0) {
            return 1;
        }
        prompt_start(&control->session.line, text);
        control->scroll = 0;

        return 0;
    case CONTROL_CHECK:
        control->checked = value != 0;

        return 0;
    case CONTROL_RADIO:
        for (i = 0; i < dialog->count; i++) {
            if (dialog->controls[i].type == CONTROL_RADIO &&
                strcmp(dialog->controls[i].name, name) == 0) {
                number++;
                if (number == value) {
                    radio_select(dialog, i);

                    return 0;
                }
            }
        }

        return 1;
    case CONTROL_LIST:
        if (value == 0) {
            control->selected = -1;

            return 0;
        }
        for (i = 0; i < control->items_n; i++) {
            if (i + 1 == value) {
                list_select(control, i);

                return 0;
            }
        }

        return 1;
    case CONTROL_GRID:
    case CONTROL_COLOR:
        if (value < 0 || value >= GRID_CELLS) {
            return 1;
        }
        control->cursor = conv_int(value);

        return 0;
    case CONTROL_TEXT:
    case CONTROL_BUTTON:
    case CONTROL_SAMPLE:
    case CONTROL_SWATCH:
    case CONTROL_CUSTOM:
        break;
    default:
        break;
    }

    return 1;
}


static int
set_items(struct dialog *dialog, const char *name, char *const *items,
          size_t count)
{
    struct control *control = find_control(dialog, name);
    char keep[PROMPT_MAX];
    int rc;
    int i;

    if (control == NULL || (control->type != CONTROL_LIST &&
                            control->type != CONTROL_SAMPLE &&
                            (control->type != CONTROL_EDIT ||
                             control->kind != EDIT_CHOICE))) {
        return 1;
    }
    snprintf(keep, sizeof keep, "%s", control->session.line.text);
    rc = items_set(control, items, count);
    control->top = 0;
    control->selected = control->items_n > 0 ? 0 : -1;
    if (control->type == CONTROL_EDIT) {
        for (i = 0; i < control->items_n; i++) {
            if (strcmp(control->items[i], keep) == 0) {
                control->selected = i;
            }
        }
        choice_show(control);
    }

    return rc;
}


/* The values which are set show at once if the dialog is open. */
int
dialog_set_text(struct dialog *dialog, const char *name, const char *text)
{
    int rc = set_text(dialog, name, text);

    if (dialog->layer != NULL) {
        draw_dialog(dialog);
    }

    return rc;
}


int
dialog_set_int(struct dialog *dialog, const char *name, int64_t value)
{
    int rc = set_int(dialog, name, value);

    if (dialog->layer != NULL) {
        draw_dialog(dialog);
    }

    return rc;
}


int
dialog_set_items(struct dialog *dialog, const char *name, char *const *items,
                 size_t count)
{
    int rc = set_items(dialog, name, items, count);

    if (dialog->layer != NULL) {
        draw_dialog(dialog);
    }

    return rc;
}


/* The color fields of a list of the roles show the colors of the chosen
 * role.  This runs after each key and mouse event and when the dialog opens;
 * the fields are set only when the choice has moved since the last time. */
static void
roles_follow(struct dialog *dialog)
{
    const struct color_scheme *scheme = colors_active();
    struct control *control = NULL;
    unsigned int role;
    int i;

    for (i = 0; i < dialog->count; i++) {
        if (dialog->controls[i].type == CONTROL_LIST &&
            dialog->controls[i].roles != 0) {
            control = &dialog->controls[i];
            break;
        }
    }
    if (control == NULL) {
        return;
    }
    if (control->selected < 0 || control->selected == control->role_shown) {
        return;
    }
    role = conv_uint(control->selected);
    control->role_shown = control->selected;
    set_int(dialog, control->field_fg,
            colors_role_entry(scheme, role, 0));
    set_int(dialog, control->field_bg,
            colors_role_entry(scheme, role, 1));
}


int
dialog_focus_name(const struct dialog *dialog, char *text, size_t size)
{
    if (dialog->count == 0 || dialog->focus < 0 ||
        dialog->focus >= dialog->count) {
        snprintf(text, size, "%s", "");

        return 1;
    }
    snprintf(text, size, "%s", dialog->controls[dialog->focus].name);

    return 0;
}


int
dialog_set_focus(struct dialog *dialog, const char *name)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        const struct control *control = &dialog->controls[i];

        if (control->type != CONTROL_TEXT &&
            strcmp(control->name, name) == 0 && tab_stop(control) != 0) {
            if (dialog->layer != NULL && dialog->done == 0) {
                dialog->focus = i;
                draw_dialog(dialog);
            } else {
                dialog->start_focus = i;
            }

            return 0;
        }
    }

    return 1;
}


void
dialog_set_hooks(const struct dialog_hooks *value)
{
    memset(&hooks, 0, sizeof hooks);
    if (value != NULL) {
        hooks = *value;
    }
}


int
dialog_type_define(const char *name, const char *draw, const char *key,
                   const char *click, const char *hover, const char *focus)
{
    struct defined_type fresh;
    int index;

    if (valid_name(name) == 0 || strlen(draw) >= DIALOG_COMMAND ||
        strlen(key) >= DIALOG_COMMAND || strlen(click) >= DIALOG_COMMAND ||
        strlen(hover) >= DIALOG_COMMAND || strlen(focus) >= DIALOG_COMMAND) {
        return 1;
    }
    memset(&fresh, 0, sizeof fresh);
    fresh.used = 1;
    snprintf(fresh.name, sizeof fresh.name, "%s", name);
    snprintf(fresh.draw, sizeof fresh.draw, "%s", draw);
    snprintf(fresh.key, sizeof fresh.key, "%s", key);
    snprintf(fresh.click, sizeof fresh.click, "%s", click);
    snprintf(fresh.hover, sizeof fresh.hover, "%s", hover);
    snprintf(fresh.focus, sizeof fresh.focus, "%s", focus);
    index = type_find(name);
    if (index < 0) {
        int i;

        for (i = 0; i < CONTROL_TYPES && index < 0; i++) {
            if (control_types[i].used == 0) {
                index = i;
            }
        }
    }
    if (index < 0) {
        return 1;
    }
    control_types[index] = fresh;

    return 0;
}


/* Cut the text to the columns which are left of a place in a control, from
 * the last whole character which fits. */
static void
cut_text(char *line, int columns)
{
    while (line[0] != '\0' && layer_text_width(line) > columns) {
        size_t length = strlen(line) - 1;

        while (length > 0 && (line[length] & 0xc0) == 0x80) {
            length--;
        }
        line[length] = '\0';
    }
}


int
dialog_paint(const struct dialog *dialog, const char *name, int x, int y,
             const char *text, enum dialog_role role)
{
    const struct control *control = find_control(dialog, name);
    char line[DIALOG_LABEL];
    uint8_t cell_role = LAYER_TEXT;

    if (control == NULL || control->type != CONTROL_CUSTOM ||
        dialog->layer == NULL || x < 0 || y < 0 || x >= control->width ||
        y >= control->height) {
        return 1;
    }
    switch (role) {
    case DIALOG_ROLE_TEXT:
        cell_role = LAYER_TEXT;
        break;
    case DIALOG_ROLE_FOCUS:
        cell_role = LAYER_FOCUS;
        break;
    case DIALOG_ROLE_HOT:
        cell_role = LAYER_HOT;
        break;
    case DIALOG_ROLE_ERROR:
        cell_role = LAYER_ERROR;
        break;
    default:
        break;
    }
    snprintf(line, sizeof line, "%s", text);
    cut_text(line, control->width - x);
    screen_text(dialog->layer->surface, control->x + LEFT_MARGIN + x,
                control->y + TOP_MARGIN + y, line, cell_role);

    return 0;
}


/* The table entry for a color of a painted text: a color from 0 to 255 is
 * that entry, and a negative color is the color of the text of the dialog for
 * the foreground or the background. */
static unsigned int
paint_entry(int entry, int is_foreground)
{
    if (entry >= 0) {
        return conv_uint(entry);
    }

    return colors_role_entry(colors_active(), LAYER_TEXT, is_foreground == 0);
}


int
dialog_paint_colors(const struct dialog *dialog, const char *name, int x,
                    int y, const char *text, int foreground, int background)
{
    const struct control *control = find_control(dialog, name);
    char line[DIALOG_LABEL];
    uint8_t role;

    if (control == NULL || control->type != CONTROL_CUSTOM ||
        dialog->layer == NULL || x < 0 || y < 0 || x >= control->width ||
        y >= control->height) {
        return 1;
    }
    role = colors_pair_role(paint_entry(foreground, 1),
                            paint_entry(background, 0), 0);
    snprintf(line, sizeof line, "%s", text);
    cut_text(line, control->width - x);
    screen_fill(dialog->layer->surface, control->x + LEFT_MARGIN + x,
                control->y + TOP_MARGIN + y, control->width - x, 1, ' ', role);
    screen_text(dialog->layer->surface, control->x + LEFT_MARGIN + x,
                control->y + TOP_MARGIN + y, line, role);

    return 0;
}


int
dialog_state_get(const struct dialog *dialog, const char *name,
                 int64_t *value)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return 1;
    }
    *value = control->state;

    return 0;
}


int
dialog_state_set(struct dialog *dialog, const char *name, int64_t value)
{
    struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return 1;
    }
    control->state = value;

    return 0;
}


/* The index of a control of the dialog, or minus one. */
static int
control_index(const struct dialog *dialog, const struct control *control)
{
    int i;

    for (i = 0; i < dialog->count; i++) {
        if (&dialog->controls[i] == control) {
            return i;
        }
    }

    return -1;
}


int
dialog_palette(const struct dialog *dialog, const char *name, int cursor,
               int left, int top)
{
    const struct control *control = find_control(dialog, name);
    struct screen *surface;
    uint8_t cursor_role;
    int x;
    int y;
    int row;
    int column;
    int i;

    if (control == NULL || control->type != CONTROL_CUSTOM ||
        dialog->layer == NULL || cursor < 0 || cursor >= GRID_CELLS ||
        left < 0 || top < 0 || left + GRID_WIDTH > control->width ||
        top + GRID_SIDE > control->height) {
        return 1;
    }
    surface = dialog->layer->surface;
    x = control->x + LEFT_MARGIN + left;
    y = control->y + TOP_MARGIN + top;
    row = cursor / GRID_SIDE;
    column = cursor % GRID_SIDE;
    cursor_role = colors_role_on_entry(LAYER_TEXT, conv_uint(cursor));
    for (i = 0; i < GRID_CELLS; i++) {
        screen_fill(surface, x + (i % GRID_SIDE) * GRID_CELL_WIDTH,
                    y + i / GRID_SIDE, GRID_CELL_WIDTH, 1, ' ', LAYER_TEXT);
    }
    screen_put(surface, x + column * GRID_CELL_WIDTH, y + row, '[',
               cursor_role);
    screen_put(surface, x + column * GRID_CELL_WIDTH + 1, y + row, ']',
               cursor_role);
    surface->grid_table = colors_active()->table;
    add_control(dialog, SCREEN_CTL_GRID, x, y, GRID_WIDTH, GRID_SIDE,
                control_index(dialog, control) == dialog->focus ?
                SCREEN_CTL_FOCUS : 0, column, row);

    return 0;
}


int
dialog_target_name(const struct dialog *dialog, char *text, size_t size)
{
    int target = grid_target(dialog);

    snprintf(text, size, "%s",
             target >= 0 ? dialog->controls[target].name : "");

    return 0;
}


int
dialog_caption_of(const struct dialog *dialog, const char *name, char *text,
                  size_t size)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL || control->type == CONTROL_TEXT) {
        return 1;
    }
    field_caption(dialog, control_index(dialog, control), text, size);

    return 0;
}


int
dialog_color_of(const struct dialog *dialog, const char *name, int64_t *value)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return 1;
    }
    *value = takes_color(control) != 0 ? field_color(control) : -1;

    return 0;
}


int
dialog_field_kind(const struct dialog *dialog, const char *name)
{
    const struct control *control = find_control(dialog, name);

    if (control == NULL) {
        return -1;
    }

    return field_kind(control);
}
