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
 * Terminals in windows.  See termwin.h and docs/TERMINAL-DESIGN.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "termwin.h"

#include "colors.h"
#include "cursor.h"
#include "rolepick.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static void
say(struct terms *terms, int is_error, const char *text)
{
    if (terms->message != NULL) {
        terms->message(terms->message_context, is_error, text);
    }
}


void
terms_init(struct terms *terms, struct windows *windows,
           struct bufferlist *buffers, struct scrap *scrap,
           terms_message_fn message, void *message_context)
{
    memset(terms, 0, sizeof *terms);
    terms->next_id = 1;
    terms->limit = TERM_SCROLLBACK_DEFAULT;
    terms->min_contrast = TERMS_MIN_CONTRAST;
    terms->windows = windows;
    terms->buffers = buffers;
    terms->scrap = scrap;
    terms->message = message;
    terms->message_context = message_context;
    snprintf(terms->prefix, sizeof terms->prefix, "%s", TERMS_PREFIX_DEFAULT);
}


/* Forget the terminal of a slot: end the process and free everything. */
static void
discard(struct terms *terms, size_t slot)
{
    struct termwin *tw = terms->table[slot];

    if (tw == NULL) {
        return;
    }
    pty_close(&tw->pty);
    term_free(tw->term);
    free(tw->queue);
    free(tw);
    terms->table[slot] = NULL;
}


void
terms_free(struct terms *terms)
{
    size_t i;

    for (i = 0; i < TERMS_MAX; i++) {
        discard(terms, i);
    }
}


struct termwin *
terms_find(const struct terms *terms, int id)
{
    size_t i;

    for (i = 0; i < TERMS_MAX; i++) {
        if (terms->table[i] != NULL && terms->table[i]->id == id) {
            return terms->table[i];
        }
    }

    return NULL;
}


size_t
terms_count(const struct terms *terms)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < TERMS_MAX; i++) {
        if (terms->table[i] != NULL) {
            count++;
        }
    }

    return count;
}


/* The windows which show a terminal live. */
static int
shows_live(const struct window *window, const struct termwin *tw)
{
    return window->term == tw->id && window->width > 0 &&
        window->height > 0;
}


/* The terminal whose buffer is the entry, or NULL. */
static struct termwin *
terminal_of_entry(const struct terms *terms, const struct bufent *entry)
{
    size_t i;

    for (i = 0; i < TERMS_MAX; i++) {
        if (terms->table[i] != NULL && entry != NULL &&
            terms->table[i]->buffer_id == entry->id) {
            return terms->table[i];
        }
    }

    return NULL;
}


/* Make the windows consistent: a window which says it shows a terminal which
 * is gone, or shows another buffer now, shows its buffer as text; a window
 * which shows the buffer of a terminal shows it live, unless it is the window
 * which the person switched to the text (term_scrollback). */
static void
clean_windows(struct terms *terms)
{
    size_t count = windows_count(terms->windows);
    size_t i;

    for (i = 0; i < count; i++) {
        struct window *window = windows_at(terms->windows, i);
        struct termwin *tw = terminal_of_entry(terms, window->entry);

        if (window->term != 0 &&
            (tw == NULL || tw->id != window->term)) {
            window->term = 0;
        }
        if (tw != NULL && window->term == 0 &&
            window->id != tw->text_window) {
            window->term = tw->id;
        }
        if (tw != NULL && tw->text_window == window->id &&
            window->term != 0) {
            window->term = 0;
        }
    }
}


/* Make the size of every terminal that of the smallest window which shows it
 * live. */
static void
fit_sizes(struct terms *terms)
{
    size_t count = windows_count(terms->windows);
    size_t slot;

    for (slot = 0; slot < TERMS_MAX; slot++) {
        struct termwin *tw = terms->table[slot];
        int columns = 0;
        int rows = 0;
        size_t i;

        if (tw == NULL) {
            continue;
        }
        for (i = 0; i < count; i++) {
            const struct window *window = windows_at(terms->windows, i);
            int x;
            int y;
            int width;
            int height;

            if (shows_live(window, tw) == 0) {
                continue;
            }
            windows_text_rect(terms->windows, window, &x, &y, &width,
                              &height);
            if (width <= 0 || height <= 0) {
                continue;
            }
            if (columns == 0 || width < columns) {
                columns = width;
            }
            if (rows == 0 || height < rows) {
                rows = height;
            }
        }
        if (columns == 0 || (columns == tw->term->columns &&
                             rows == tw->term->rows)) {
            continue;
        }
        if (term_resize(tw->term, columns, rows) == 0 &&
            tw->pty.master >= 0) {
            pty_resize(&tw->pty, tw->term->columns, tw->term->rows);
        }
        if (tw->exited == 0 || tw->pty.master >= 0) {
            tw->has_selection = 0;
        }
    }
}


/* ---- Writing to the program ---- */

static void
flush(struct termwin *tw)
{
    while (tw->queue_length > 0 && tw->pty.master >= 0) {
        long put = pty_write(&tw->pty, tw->queue, tw->queue_length);

        if (put <= 0) {
            break;
        }
        memmove(tw->queue, tw->queue + put, tw->queue_length - conv_size(put));
        tw->queue_length -= conv_size(put);
    }
}


static void
enqueue(struct termwin *tw, const char *data, size_t length)
{
    if (tw->exited != 0 || length == 0) {
        return;
    }
    if (tw->queue_length + length > TERMS_QUEUE_MAX) {
        return;
    }
    if (tw->queue_length + length > tw->queue_capacity) {
        size_t capacity = tw->queue_length + length + 256;
        char *bigger = realloc(tw->queue, capacity);

        if (bigger == NULL) {
            return;
        }
        tw->queue = bigger;
        tw->queue_capacity = capacity;
    }
    memcpy(tw->queue + tw->queue_length, data, length);
    tw->queue_length += length;
    flush(tw);
}


int
terms_send(struct terms *terms, int id, const char *text, size_t length)
{
    struct termwin *tw = terms_find(terms, id);

    if (tw == NULL || tw->exited != 0) {
        return 1;
    }
    enqueue(tw, text, length);

    return 0;
}


int
terms_paste(struct terms *terms, int id, const char *text, size_t length)
{
    struct termwin *tw = terms_find(terms, id);
    char *bytes;
    size_t count;

    if (tw == NULL || tw->exited != 0) {
        return 1;
    }
    bytes = term_paste_bytes(text, length, tw->term->bracketed_paste,
                             &count);
    if (bytes == NULL) {
        return 1;
    }
    enqueue(tw, bytes, count);
    free(bytes);

    return 0;
}


/* ---- Opening and closing ---- */

/* The base name of a program, for the name of the buffer. */
static const char *
base_name(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash != NULL ? slash + 1 : path;
}


int
terms_open(struct terms *terms, const char *const *argv,
           const char *directory, char *error, size_t size)
{
    struct termwin *tw;
    struct bufent *entry;
    struct window *window = terms->windows->current;
    char name[TERMS_NAME];
    const char *program = argv != NULL && argv[0] != NULL ? argv[0] :
        getenv("SHELL");
    int columns = TERMS_COLUMNS;
    int rows = TERMS_ROWS;
    size_t slot;
    int x;
    int y;

    for (slot = 0; slot < TERMS_MAX && terms->table[slot] != NULL; slot++) {
    }
    if (slot == TERMS_MAX) {
        snprintf(error, size, "Too many terminals.");

        return 0;
    }
    tw = calloc(1, sizeof *tw);
    if (tw == NULL) {
        snprintf(error, size, "Out of memory.");

        return 0;
    }
    windows_text_rect(terms->windows, window, &x, &y, &columns, &rows);
    if (columns < 1 || rows < 1) {
        columns = TERMS_COLUMNS;
        rows = TERMS_ROWS;
    }
    tw->term = term_new(columns, rows);
    if (tw->term == NULL) {
        free(tw);
        snprintf(error, size, "Out of memory.");

        return 0;
    }
    term_set_colors(tw->term,
                    conv_uchar(colors_role_entry(colors_active(), ROLE_TEXT,
                                                 0)),
                    conv_uchar(colors_role_entry(colors_active(), ROLE_TEXT,
                                                 1)));
    term_set_limit(tw->term, terms->limit);
    tw->pty.master = -1;
    if (pty_open(&tw->pty, argv, directory, NULL, tw->term->columns,
                 tw->term->rows, error, size) != 0) {
        term_free(tw->term);
        free(tw);

        return 0;
    }
    snprintf(name, sizeof name, "*term:%s*",
             program != NULL && program[0] != '\0' ?
             base_name(program) : "sh");
    entry = bufferlist_add(terms->buffers, name, 1);
    if (entry == NULL) {
        pty_close(&tw->pty);
        term_free(tw->term);
        free(tw);
        snprintf(error, size, "No room for another buffer.");

        return 0;
    }
    tw->id = terms->next_id;
    terms->next_id++;
    tw->buffer_id = entry->id;
    terms->table[slot] = tw;
    windows_attach(terms->windows, window, entry);
    window->term = tw->id;
    fit_sizes(terms);

    return tw->id;
}


int
terms_close(struct terms *terms, int id)
{
    size_t slot;
    int buffer_id;
    struct bufent *entry;

    for (slot = 0; slot < TERMS_MAX; slot++) {
        if (terms->table[slot] != NULL && terms->table[slot]->id == id) {
            break;
        }
    }
    if (slot == TERMS_MAX) {
        return 1;
    }
    buffer_id = terms->table[slot]->buffer_id;
    discard(terms, slot);
    clean_windows(terms);
    entry = bufferlist_find_id(terms->buffers, buffer_id);
    if (entry != NULL) {
        windows_delete_buffer(terms->windows, entry);
    }

    return 0;
}


int
terms_running(const struct terms *terms, int id)
{
    const struct termwin *tw = terms_find(terms, id);

    return tw != NULL && tw->exited == 0;
}


int
terms_current(const struct terms *terms)
{
    const struct window *window = terms->windows->current;
    size_t i;

    if (window->entry == NULL) {
        return 0;
    }
    for (i = 0; i < TERMS_MAX; i++) {
        if (terms->table[i] != NULL &&
            terms->table[i]->buffer_id == window->entry->id) {
            return terms->table[i]->id;
        }
    }

    return 0;
}


int
terms_live(const struct terms *terms, int id)
{
    return id != 0 && terms->windows->current->term == id;
}


const char *
terms_title(const struct terms *terms, int id)
{
    const struct termwin *tw = terms_find(terms, id);
    const struct bufent *entry;

    if (tw == NULL) {
        return "";
    }
    if (term_title(tw->term)[0] != '\0') {
        return term_title(tw->term);
    }
    entry = bufferlist_find_id(terms->buffers, tw->buffer_id);

    return entry != NULL ? entry->name : "";
}


size_t
terms_list(const struct terms *terms, int *ids, size_t max)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < TERMS_MAX && count < max; i++) {
        if (terms->table[i] != NULL) {
            ids[count] = terms->table[i]->id;
            count++;
        }
    }

    return count;
}


void
terms_set_prefix(struct terms *terms, const char *name)
{
    snprintf(terms->prefix, sizeof terms->prefix, "%s", name);
}


/* ---- Lines of the terminal as text ---- */

/* The cells of line v of the scrollback followed by the screen, and how many
 * of them count; NULL when there is no such line. */
static const struct term_cell *
line_cells(const struct termwin *tw, long v, int *count)
{
    long scrolled = conv_i64(term_scrollback_count(tw->term));

    if (v < 0) {
        return NULL;
    }
    if (v < scrolled) {
        const struct term_row *row = term_scrollback_row(tw->term,
                                                          conv_size(v));

        *count = row->length;

        return row->cells;
    }
    if (v - scrolled >= tw->term->rows) {
        return NULL;
    }
    *count = tw->term->columns;

    return term_cell(tw->term, 0, conv_int(v - scrolled));
}


/* Add the text of cells (a slice of a line) and a line feed to a block. */
static int
append_line(char **text, size_t *length, size_t *capacity,
            const struct term_cell *cells, int count, int add_newline)
{
    char line[TERM_MAX_COLUMNS * 4 + 8];
    size_t n = count > 0 ? term_cells_text(cells, count, line,
                                           sizeof line) : 0;

    if (*length + n + 2 > *capacity) {
        size_t bigger = (*length + n + 2) * 2;
        char *grown = realloc(*text, bigger);

        if (grown == NULL) {
            return 1;
        }
        *text = grown;
        *capacity = bigger;
    }
    memcpy(*text + *length, line, n);
    *length += n;
    if (add_newline != 0) {
        (*text)[*length] = '\n';
        (*length)++;
    }
    (*text)[*length] = '\0';

    return 0;
}


/* The code of the screen cell for a cell of the terminal: the second half of
 * a wide character says which character it is, and a half which the window or
 * the line cuts off is a blank. */
static uint32_t
shown_code(const struct term_cell *cells, int column, int count, int width)
{
    uint32_t ch = cells[column].ch;

    if (ch == TERM_WIDE_TAIL) {
        if (column > 0 && term_char_width(cells[column - 1].ch) == 2) {
            return cells[column - 1].ch | SCREEN_TAIL;
        }

        return ' ';
    }
    if (term_char_width(ch) == 2 &&
        (column + 1 >= width || column + 1 >= count ||
         cells[column + 1].ch != TERM_WIDE_TAIL)) {
        return ' ';
    }

    return ch;
}


char *
terms_text(const struct terms *terms, int id, int what, size_t *length)
{
    const struct termwin *tw = terms_find(terms, id);
    char *text = NULL;
    size_t used = 0;
    size_t capacity = 0;
    long first;
    long last;
    int column_first = 0;
    int column_last = TERM_MAX_COLUMNS;
    long v;

    *length = 0;
    if (tw == NULL) {
        return NULL;
    }
    if (what == 0) {
        long line_a = tw->select_line[0];
        long line_b = tw->select_line[1];
        int column_a = tw->select_column[0];
        int column_b = tw->select_column[1];

        if (tw->has_selection == 0) {
            return NULL;
        }
        if (line_a > line_b || (line_a == line_b && column_a > column_b)) {
            long swap_line = line_a;
            int swap_column = column_a;

            line_a = line_b;
            column_a = column_b;
            line_b = swap_line;
            column_b = swap_column;
        }
        first = line_a;
        last = line_b;
        column_first = column_a;
        column_last = column_b;
    } else if (what == 1) {
        first = conv_i64(term_scrollback_count(tw->term));
        last = first + tw->term->rows - 1;
    } else {
        first = 0;
        last = conv_i64(term_scrollback_count(tw->term)) + tw->term->rows - 1;
    }
    for (v = first; v <= last; v++) {
        int count = 0;
        const struct term_cell *cells = line_cells(tw, v, &count);
        int from = v == first && what == 0 ? column_first : 0;
        int to = v == last && what == 0 ? column_last + 1 : count;

        if (cells == NULL) {
            break;
        }
        if (to > count) {
            to = count;
        }
        if (append_line(&text, &used, &capacity, cells + (from < to ? from : 0),
                        from < to ? to - from : 0, v < last) != 0) {
            free(text);

            return NULL;
        }
    }
    if (text == NULL) {
        text = malloc(1);
        if (text != NULL) {
            text[0] = '\0';
        }
    }
    /* A screen or scrollback copy has no trailing empty lines. */
    while (what != 0 && used > 0 && text != NULL && text[used - 1] == '\n') {
        used--;
        text[used] = '\0';
    }
    *length = used;

    return text;
}


int
terms_copy(struct terms *terms, int id, int what)
{
    size_t length;
    char *text = terms_text(terms, id, what, &length);
    int result;

    if (text == NULL || length == 0) {
        free(text);

        return 1;
    }
    result = scrap_set(terms->scrap, SCRAP_CHAR, text, length, 0, 0) != 0;
    free(text);

    return result;
}


int
terms_scrollback(struct terms *terms, int id, int on)
{
    struct termwin *tw = terms_find(terms, id);
    struct window *window = terms->windows->current;
    struct bufent *entry;

    if (tw == NULL) {
        return 1;
    }
    entry = bufferlist_find_id(terms->buffers, tw->buffer_id);
    if (entry == NULL) {
        return 1;
    }
    if (on == 0) {
        if (window->entry != entry) {
            return 1;
        }
        tw->text_window = 0;
        window->term = id;
        fit_sizes(terms);

        return 0;
    }
    {
        size_t length;
        char *text = terms_text(terms, id, 2, &length);
        struct view *view;
        struct bufent *current = window->entry;

        if (text == NULL) {
            return 1;
        }
        text[length] = '\0';
        if (current != entry) {
            windows_attach(terms->windows, window, entry);
        }
        window->term = 0;
        tw->text_window = window->id;
        if (buffer_load_bytes(entry->buffer, text, length) != 0) {
            free(text);

            return 1;
        }
        free(text);
        buffer_mark_saved(entry->buffer);
        view = windows_view(terms->windows, window);
        view->buffer = entry->buffer;
        view_end_of_buffer(view);
    }

    return 0;
}


/* ---- Reading from the program ---- */

/* Show the end of the process in the window of the terminal. */
static void
show_exit(struct termwin *tw)
{
    char line[96];
    int status = tw->pty.signaled != 0 ? 128 + tw->pty.status :
        tw->pty.status;

    tw->status = status;
    snprintf(line, sizeof line, "\r\n[Process exited with status %d]\r\n",
             status);
    term_feed(tw->term, line, strlen(line));
    tw->exited = 1;
    tw->offset = 0;
}


static void
read_output(struct termwin *tw)
{
    char data[TERMS_READ_SIZE];
    int round;

    for (round = 0; round < TERMS_READ_ROUNDS && tw->eof == 0; round++) {
        long got = pty_read(&tw->pty, data, sizeof data);

        if (got < 0) {
            tw->eof = 1;
        } else if (got == 0) {
            break;
        } else {
            term_feed(tw->term, data, conv_size(got));
        }
    }
    for (;;) {
        size_t n = term_reply(tw->term, data, sizeof data);

        if (n == 0) {
            break;
        }
        enqueue(tw, data, n);
    }
}


void
terms_poll(struct terms *terms)
{
    size_t slot;

    clean_windows(terms);
    for (slot = 0; slot < TERMS_MAX; slot++) {
        struct termwin *tw = terms->table[slot];

        if (tw == NULL) {
            continue;
        }
        if (bufferlist_find_id(terms->buffers, tw->buffer_id) == NULL) {
            discard(terms, slot);

            continue;
        }
        if (tw->exited != 0) {
            continue;
        }
        read_output(tw);
        flush(tw);
        if (pty_poll_exit(&tw->pty) != 0) {
            /* What the process wrote before it ended is shown first. */
            tw->eof = 0;
            read_output(tw);
            show_exit(tw);
            pty_close(&tw->pty);
            tw->queue_length = 0;
        }
    }
    clean_windows(terms);
    fit_sizes(terms);
}


int
terms_wait_ms(const struct terms *terms)
{
    size_t i;

    for (i = 0; i < TERMS_MAX; i++) {
        if (terms->table[i] != NULL && terms->table[i]->exited == 0) {
            return TERMS_WAIT_MS;
        }
    }

    return -1;
}


size_t
terms_fds(const struct terms *terms, int *fds, size_t max)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < TERMS_MAX && count < max; i++) {
        const struct termwin *tw = terms->table[i];

        if (tw != NULL && tw->exited == 0 && tw->eof == 0 &&
            tw->pty.master >= 0) {
            fds[count] = tw->pty.master;
            count++;
        }
    }

    return count;
}


/* ---- Keys and the mouse ---- */

/* The terminal which the current window shows live, or NULL. */
static struct termwin *
live_terminal(const struct terms *terms)
{
    const struct window *window = terms->windows->current;

    if (window->term == 0) {
        return NULL;
    }

    return terms_find(terms, window->term);
}


static void
scroll_back(struct termwin *tw, int lines)
{
    long most = conv_i64(term_scrollback_count(tw->term));
    long offset = conv_long(tw->offset) + lines;

    if (offset < 0) {
        offset = 0;
    }
    if (offset > most) {
        offset = most;
    }
    tw->offset = conv_int(offset);
}


int
terms_key(struct terms *terms, const char *name, const char *text, int mods)
{
    struct termwin *tw = live_terminal(terms);
    char bytes[64];
    size_t count;

    if (tw == NULL) {
        return 0;
    }

    /* The press of a modifier key or of a key without a name is no key: the
     * keys which follow it are the ones which count. */
    if (strncmp(name, "key-0x", 6) == 0) {
        return 1;
    }
    if (tw->exited != 0) {
        terms_close(terms, tw->id);

        return 1;
    }
    if (tw->prefix_pending != 0) {
        tw->prefix_pending = 0;
        if (strcmp(name, terms->prefix) != 0) {
            return 0;
        }
        count = term_key_bytes(name, text, mods, 0, bytes, sizeof bytes);
        enqueue(tw, bytes, count);

        return 1;
    }
    if (strcmp(name, terms->prefix) == 0) {
        tw->prefix_pending = 1;
        say(terms, 0, "Terminal: type a command of the editor, or the "
            "same key again to send it to the program.");

        return 1;
    }
    if (strcmp(name, "Shift-PgUp") == 0) {
        scroll_back(tw, tw->term->rows - 1);

        return 1;
    }
    if (strcmp(name, "Shift-PgDn") == 0) {
        scroll_back(tw, -(tw->term->rows - 1));

        return 1;
    }
    if (strcmp(name, "Shift-Ins") == 0) {
        const char *bytes_of_scrap = NULL;
        size_t length = 0;

        if (scrap_get(terms->scrap, &bytes_of_scrap, &length) !=
            SCRAP_NONE) {
            terms_paste(terms, tw->id, bytes_of_scrap, length);
        }

        return 1;
    }
    count = term_key_bytes(name, text, mods, tw->term->application_cursor,
                           bytes, sizeof bytes);
    if (count > 0) {
        tw->offset = 0;
        tw->has_selection = 0;
        enqueue(tw, bytes, count);
    }

    return 1;
}


/* The position of a cell of the window in lines of the terminal. */
static int
locate(const struct terms *terms, const struct termwin *tw, int column,
       int row, long *line, int *cell_column)
{
    const struct window *window = windows_window_at(terms->windows, column,
                                                    row);
    int x;
    int y;
    int width;
    int height;

    if (window == NULL || shows_live(window, tw) == 0) {
        return 1;
    }
    windows_text_rect(terms->windows, window, &x, &y, &width, &height);
    if (column < x || column >= x + width || row < y || row >= y + height) {
        return 1;
    }
    *line = conv_i64(term_scrollback_count(tw->term)) - tw->offset + (row - y);
    *cell_column = column - x;

    return 0;
}


int
terms_mouse(struct terms *terms, int action, int button, int column, int row)
{
    struct window *under = windows_window_at(terms->windows, column, row);
    struct termwin *tw;
    long line = 0;
    int cell_column = 0;

    if (under == NULL || under->term == 0) {
        /* A drag which started in a terminal goes on outside it. */
        tw = NULL;
        {
            size_t i;

            for (i = 0; i < TERMS_MAX; i++) {
                if (terms->table[i] != NULL &&
                    terms->table[i]->selecting != 0) {
                    tw = terms->table[i];
                }
            }
        }
        if (tw == NULL) {
            return 0;
        }
    } else {
        tw = terms_find(terms, under->term);
        if (tw == NULL) {
            return 0;
        }
    }
    if (action == TERMS_PRESS && (button == 4 || button == 5)) {
        scroll_back(tw, button == 4 ? TERMS_WHEEL_LINES : -TERMS_WHEEL_LINES);

        return 1;
    }
    if (button != 1) {
        return 0;
    }
    if (action == TERMS_PRESS) {
        if (under == NULL || under->term == 0 ||
            locate(terms, tw, column, row, &line, &cell_column) != 0) {
            return 0;
        }
        if (under != terms->windows->current) {
            windows_focus(terms->windows, under);
        }
        tw->selecting = 1;
        tw->has_selection = 0;
        tw->select_line[0] = line;
        tw->select_column[0] = cell_column;
        tw->select_line[1] = line;
        tw->select_column[1] = cell_column;

        return 1;
    }
    if (tw->selecting == 0) {
        return 0;
    }
    if (locate(terms, tw, column, row, &line, &cell_column) == 0) {
        tw->select_line[1] = line;
        tw->select_column[1] = cell_column;
        tw->has_selection = tw->select_line[0] != line ||
            tw->select_column[0] != cell_column;
    }
    if (action == TERMS_RELEASE) {
        tw->selecting = 0;
        if (tw->has_selection != 0) {
            terms_copy(terms, tw->id, 0);
        }
    }

    return 1;
}


/* ---- Drawing ---- */

static int
selected(const struct termwin *tw, long v, int column)
{
    long line_a = tw->select_line[0];
    long line_b = tw->select_line[1];
    int column_a = tw->select_column[0];
    int column_b = tw->select_column[1];

    if (tw->has_selection == 0) {
        return 0;
    }
    if (line_a > line_b || (line_a == line_b && column_a > column_b)) {
        long swap_line = line_a;
        int swap_column = column_a;

        line_a = line_b;
        column_a = column_b;
        line_b = swap_line;
        column_b = swap_column;
    }
    if (v < line_a || v > line_b) {
        return 0;
    }
    if (v == line_a && column < column_a) {
        return 0;
    }
    if (v == line_b && column > column_b) {
        return 0;
    }

    return 1;
}


/* The ratios of contrast which the key terminal::min_contrast may ask for. */
#define CONTRAST_MAX 21

static int
is_readable(const struct color_scheme *scheme, long min_contrast, uint8_t fg,
            uint8_t bg)
{
    static const double need[CONTRAST_MAX + 1] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18,
        19, 20, 21
    };

    return rolepick_ratio(&scheme->table[fg], &scheme->table[bg]) >=
        need[min_contrast];
}


uint8_t
terms_readable_fg(const struct color_scheme *scheme, long min_contrast,
                  uint8_t fg, uint8_t bg)
{
    uint8_t text;
    uint8_t white;
    uint8_t black;
    unsigned int number;

    if (scheme == NULL || min_contrast <= 0 || min_contrast > CONTRAST_MAX ||
        is_readable(scheme, min_contrast, fg, bg) != 0) {
        return fg;
    }
    for (number = 0; number < 8; number++) {
        if (colors_palette_entry(scheme, number) == fg) {
            uint8_t bright = conv_uchar(colors_palette_entry(scheme,
                                                             number + 8));

            if (is_readable(scheme, min_contrast, bright, bg) != 0) {
                return bright;
            }
            break;
        }
    }
    text = conv_uchar(colors_role_entry(scheme, ROLE_TEXT, 0));
    if (is_readable(scheme, min_contrast, text, bg) != 0) {
        return text;
    }
    white = conv_uchar(colors_palette_entry(scheme, 15));
    black = conv_uchar(colors_palette_entry(scheme, 0));

    return rolepick_ratio(&scheme->table[white], &scheme->table[bg]) >=
           rolepick_ratio(&scheme->table[black], &scheme->table[bg]) ?
           white : black;
}


void
terms_set_contrast(struct terms *terms, const struct color_scheme *scheme,
                   long min_contrast)
{
    terms->scheme = scheme;
    terms->min_contrast = min_contrast;
}


void
terms_draw(void *context, const struct window *window, struct screen *screen,
           int x, int y, int width, int height, int current)
{
    const struct terms *terms = context;
    const struct termwin *tw = terms_find(terms, window->term);
    long scrolled;
    int row;

    if (tw == NULL) {
        return;
    }
    scrolled = conv_i64(term_scrollback_count(tw->term));
    for (row = 0; row < height; row++) {
        long v = scrolled - tw->offset + row;
        int count = 0;
        const struct term_cell *cells = line_cells(tw, v, &count);
        int column;

        for (column = 0; column < width; column++) {
            uint32_t ch = ' ';
            uint8_t role = ROLE_TEXT;
            uint8_t attr = 0;

            if (cells != NULL && column < count) {
                uint8_t fg = cells[column].fg;
                uint8_t bg = cells[column].bg;

                ch = shown_code(cells, column, count, width);
                attr = cells[column].attr;
                if (selected(tw, v, column) != 0) {
                    role = ROLE_BLOCK;
                } else {
                    fg = terms_readable_fg(terms->scheme, terms->min_contrast,
                                           fg, bg);
                    role = colors_pair_role(fg, bg, 0);
                }
            } else if (cells != NULL && column < tw->term->columns) {
                uint8_t fg = tw->term->default_fg;
                uint8_t bg = tw->term->default_bg;

                if (selected(tw, v, column) != 0) {
                    role = ROLE_BLOCK;
                } else {
                    fg = terms_readable_fg(terms->scheme, terms->min_contrast,
                                           fg, bg);
                    role = colors_pair_role(fg, bg, 0);
                }
            } else if (selected(tw, v, column) != 0) {
                role = ROLE_BLOCK;
            }
            screen_put_styled(screen, x + column, y + row, ch, role, attr);
        }
    }
    if (current != 0 && tw->offset == 0 && tw->exited == 0 &&
        tw->term->cursor_visible != 0 && tw->term->x < width &&
        tw->term->y < height) {
        struct cell *cell = screen_cell(screen, x + tw->term->x,
                                        y + tw->term->y);

        if (cell != NULL) {
            cell->role = ROLE_CURSOR;
        }
    }
}
