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
 * Drawing of the windows.  See windraw.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "windraw.h"

#include "matchmark.h"

#include <limits.h>
#include <stdint.h>

#include "colordraw.h"
#include "colors.h"
#include "highlight.h"
#include "marks.h"
#include "scrollbar.h"
#include "conv.h"

#include <stdio.h>
#include <string.h>

#define FG_TEXT COLOR_FG(ROLE_TEXT)
#define BG_TEXT COLOR_BG(ROLE_TEXT)
#define FG_CURSOR COLOR_FG(ROLE_CURSOR)
#define BG_CURSOR COLOR_BG(ROLE_CURSOR)
#define FG_TITLE COLOR_FG(ROLE_TITLE)
#define BG_TITLE COLOR_BG(ROLE_TITLE)
#define FG_BORDER COLOR_FG(ROLE_BORDER)
#define BG_BORDER COLOR_BG(ROLE_BORDER)
#define FG_BLOCK COLOR_FG(ROLE_BLOCK)
#define BG_BLOCK COLOR_BG(ROLE_BLOCK)
#define FG_INACTIVE COLOR_FG(ROLE_BORDER_INACTIVE)
#define BG_INACTIVE COLOR_BG(ROLE_BORDER_INACTIVE)

#define VERTICAL_LINE 0x2502


/* The conversion from the sizes of the buffer and view (size_t) to those of
 * the screen (int) is here and nowhere else in this file. */
static int
to_int(size_t value)
{
    return value > INT_MAX ? INT_MAX : conv_uint_to_int(value);
}


static size_t
to_size(int value)
{
    return value > 0 ? conv_size(value) : 0;
}


/* One window is shown: the title row is the title bar of the editor. */
static int
single(const struct windows *windows)
{
    return windows->root->first == NULL || windows->zoomed != NULL;
}


uint32_t
windraw_glyph(uint32_t code, int valid)
{
    if (valid == 0) {
        return 0xfffd;
    }
    if (code < 0x20 || code == 0x7f) {
        return 0x00b7;
    }

    return code;
}


/* The foreground of the cells of a part of the text with a role of the
 * scanner (enum lang_role).  The background stays that of the text. */
uint8_t
windraw_role_color(unsigned int role)
{
    switch (role) {
    case LANG_COMMENT:
        return COLOR_FG(ROLE_COMMENT);
    case LANG_STRING:
        return COLOR_FG(ROLE_STRING);
    case LANG_CHARACTER:
        return COLOR_FG(ROLE_CHARACTER);
    case LANG_KEYWORD:
        return COLOR_FG(ROLE_KEYWORD);
    case LANG_NUMBER:
        return COLOR_FG(ROLE_NUMBER);
    case LANG_PREPROCESSOR:
        return COLOR_FG(ROLE_PREPROCESSOR);
    default:
        return FG_TEXT;
    }
}


/* The class of a role of the scanner, or LANG_CLASS_COUNT. */
static size_t
class_of_role(unsigned int role)
{
    switch (role) {
    case LANG_COMMENT:
        return LANG_CLASS_COMMENT;
    case LANG_STRING:
        return LANG_CLASS_STRING;
    case LANG_CHARACTER:
        return LANG_CLASS_CHARACTER;
    case LANG_KEYWORD:
        return LANG_CLASS_KEYWORD;
    case LANG_NUMBER:
        return LANG_CLASS_NUMBER;
    case LANG_PREPROCESSOR:
        return LANG_CLASS_PREPROCESSOR;
    default:
        return LANG_CLASS_COUNT;
    }
}


/*
 * The palette numbers of the colors which a person chose for the classes of
 * the language of a window (lang::NAME::color-CLASS), or -1 for a class which
 * has none.  The color is the nearest one of the scheme, leaving out the
 * numbers of the roles (16 to 73), whose colors change with the scheme.
 */
static void
class_colors(const struct windows *windows, const struct language *lang,
             int *out)
{
    size_t c;

    for (c = 0; c < LANG_CLASS_COUNT; c++) {
        struct rgb want;
        int64_t best = 0;
        unsigned int number;

        out[c] = -1;
        if (lang == NULL || windows->scheme == NULL ||
            lang->class_color[c][0] == '\0' ||
            colors_parse_color(lang->class_color[c], &want) != 0) {
            continue;
        }
        for (number = 0; number < PALETTE_COUNT; number++) {
            const struct rgb *have = &windows->scheme->palette[number];
            int64_t dr = have->red;
            int64_t dg = have->green;
            int64_t db = have->blue;
            int64_t distance;

            dr -= want.red;
            dg -= want.green;
            db -= want.blue;
            if (number >= COLORS_ROLE_BASE && number < 2 * ROLE_COUNT + 16) {
                continue;
            }
            distance = dr * dr + dg * dg + db * db;
            if (out[c] < 0 || distance < best) {
                out[c] = conv_uint_to_int(number);
                best = distance;
            }
        }
    }
}


/* Draw the part of a line of text which is inside the window.  "roles" has
 * the role of every byte of the line, or is NULL; a character takes the role
 * of its first byte.  "chosen" holds the palette numbers a person chose for
 * the classes of the language, or -1 (class_colors). */
static void
draw_text_line(struct screen *screen, int x, int row, int limit,
               const struct buffer *buffer, size_t line, size_t left,
               size_t width, const unsigned char *roles, size_t role_count,
               const int *chosen)
{
    const char *text;
    size_t length = 0;
    size_t offset = 0;
    size_t column = 0;
    int shown = -1;             /* The cell of the last character drawn. */

    text = buffer_line_text(buffer, line, &length);
    while (text != NULL && offset < length) {
        uint32_t code = 0;
        size_t size = buffer_decode(text, length, offset, &code);
        int valid = !(size == 1 && (text[offset] & 0x80) != 0);
        size_t cells = buffer_char_columns(text, length, offset);

        /* The marks of the last character of the window are still wanted. */
        if (column >= left + width && cells != 0) {
            break;
        }
        if (text[offset] == '\t') {
            column = buffer_next_tab_stop(buffer, column);
            shown = -1;
        } else if (cells == 0) {
            if (shown >= 0) {
                screen_add_mark(screen, shown, row, code);
            }
        } else {
            shown = -1;
            /* A wide character which the window cuts is left blank. */
            if (column >= left && column + cells <= left + width &&
                x + to_int(column - left + cells) <= limit) {
                uint8_t fg = FG_TEXT;

                if (roles != NULL && offset < role_count) {
                    size_t class = class_of_role(roles[offset]);

                    fg = windraw_role_color(roles[offset]);
                    if (class != LANG_CLASS_COUNT && chosen[class] >= 0) {
                        fg = conv_uchar(chosen[class]);
                    }
                }
                shown = x + to_int(column - left);
                screen_put_char(screen, shown, row,
                                windraw_glyph(code, valid), fg, BG_TEXT, 0);
            }
            column += cells;
        }
        offset += size;
    }
}


/* Put the colors of the marked block on the cells of a row from the screen
 * column "first" up to but not including "last" (columns of the text). */
static void
block_cells(struct screen *screen, int x, int row, int width, size_t left,
            size_t first, size_t last)
{
    size_t column;

    for (column = first > left ? first : left;
         column < last && column < left + conv_size(width); column++) {
        struct cell *cell = screen_cell(screen, x + to_int(column - left),
                                        row);

        if (cell != NULL) {
            cell->fg = FG_BLOCK;
            cell->bg = BG_BLOCK;
        }
    }
}


/* Draw the marked block of the current buffer over the text of a window which
 * shows it.  The cursor is the other end of the block. */
static void
draw_block(const struct windows *windows, struct window *window,
           struct screen *screen, int x, int y, int width, int height,
           const struct view *view)
{
    struct marks *marks;
    struct mark_block block;
    const struct buffer *buffer = window->entry->buffer;
    int row;

    if (window->entry != windows->list->active) {
        return;
    }
    marks = bufferlist_marks(windows->list, window->entry);
    if (marks == NULL ||
        marks_block(marks, windows->live->line, windows->live->column,
                    &block) != 0 || block.empty != 0) {
        return;
    }
    for (row = 0; row < height; row++) {
        size_t line = view->top + to_size(row);
        size_t first = 0;
        size_t last = 0;

        if (line < block.line || line > block.end_line) {
            continue;
        }
        if (block.kind == MARK_LINE) {
            last = SIZE_MAX;
        } else if (block.kind == MARK_COLUMN) {
            first = block.first_column;
            last = block.last_column + 1;
        } else {
            first = line == block.line ?
                buffer_column_of_offset(buffer, line, block.offset) : 0;
            last = line == block.end_line ?
                buffer_column_of_offset(buffer, line, block.end_offset) :
                buffer_end_column(buffer, line) + 1;
        }
        block_cells(screen, x, y + row, width, view->left, first, last);
    }
}


/* Copy the text which fits in the given number of cells, whole characters
 * only. */
static void
fit_text(const char *text, int cells, char *out, size_t size)
{
    size_t used = buffer_fit_columns(text, strlen(text), to_size(cells),
                                     NULL);

    if (used + 1 > size) {
        used = size - 1;
        while (used > 0 && (text[used] & 0xc0) == 0x80) {
            used--;
        }
    }
    memcpy(out, text, used);
    out[used] = '\0';
}


void
windraw_title(const struct windows *windows, const struct window *window,
              char *text, size_t size)
{
    struct bufent *entry = window->entry;
    const struct file *file = bufferlist_file(windows->list, entry);
    int read_only = buffer_read_only(entry->buffer) != 0;
    int modified = read_only == 0 && file_is_modified(file) != 0;

    if (single(windows) != 0) {
        snprintf(text, size, " lmsb - %s%s",
                 file->path != NULL ? file->path :
                 window->term != 0 || entry->titled != 0 ?
                 entry->name : "(new)",
                 read_only != 0 ? "  [read only]" :
                 modified != 0 ? "  [modified]" : "");
    } else {
        snprintf(text, size, " %s%s%s", read_only != 0 ? "%" : "",
                 entry->name, modified != 0 ? "*" : "");
    }
}


/* The cursor covers a whole character: both cells of a wide one, also when
 * it stands on the second. */
static void
paint_cursor(struct screen *screen, int column, int row, int limit)
{
    struct cell *cell = screen_cell(screen, column, row);
    int last = column;

    if (cell == NULL) {
        return;
    }
    if ((cell->ch & SCREEN_TAIL) != 0) {
        column--;
    } else if (column + 1 < limit) {
        const struct cell *next = screen_cell(screen, column + 1, row);

        if (next != NULL && next->ch == (cell->ch | SCREEN_TAIL)) {
            last = column + 1;
        }
    }
    for (; column <= last; column++) {
        cell = screen_cell(screen, column, row);
        if (cell != NULL) {
            cell->fg = FG_CURSOR;
            cell->bg = BG_CURSOR;
        }
    }
}


static void
draw_window(const struct windows *windows, struct window *window,
            struct screen *screen)
{
    struct view *view = windows_view(windows, window);
    int current = window == windows->current;
    int x;
    int y;
    int width;
    int height;
    int row;
    uint8_t fg = current != 0 ? FG_TITLE : FG_INACTIVE;
    uint8_t bg = current != 0 ? BG_TITLE : BG_INACTIVE;
    uint8_t attr = current != 0 ? CELL_BOLD : 0;
    char title[PATH_MAX + 64];
    char shown[PATH_MAX + 64];
    char position[48];
    int chosen[LANG_CLASS_COUNT];
    int room;

    windows_text_rect(windows, window, &x, &y, &width, &height);
    if (window->width == 0 || window->height == 0) {
        return;
    }
    screen_fill(screen, window->x, window->y, window->width, 1, ' ', fg, bg);
    screen_fill(screen, x, y, width, height, ' ', FG_TEXT, BG_TEXT);
    windraw_title(windows, window, title, sizeof title);
    room = width;
    if (single(windows) == 0 && window->term == 0) {
        snprintf(position, sizeof position, "%zu:%zu ", view->line + 1,
                 view->column + 1);
        room = width - to_int(strlen(position));
        screen_text_styled(screen, x + width - to_int(strlen(position)),
                           window->y, position, fg, bg, attr);
    }
    fit_text(title, room > 0 ? room : 0, shown, sizeof shown);
    screen_text_styled(screen, x, window->y, shown, fg, bg, attr);
    class_colors(windows, windows->highlight != NULL ?
                 highlight_language(windows->highlight, window->entry) : NULL,
                 chosen);
    for (row = 0; row < height; row++) {
        const unsigned char *roles = NULL;
        size_t role_count = 0;

        if (windows->highlight != NULL) {
            role_count = highlight_line(windows->highlight, window->entry,
                                        view->top + to_size(row), &roles);
        }
        draw_text_line(screen, x, y + row, x + width, window->entry->buffer,
                       view->top + to_size(row), view->left, to_size(width),
                       roles, role_count, chosen);
    }
    draw_block(windows, window, screen, x, y, width, height, view);
    matchmark_paint(windows->match, screen, x, y, width, height, view,
                    window->entry->buffer, current);
    if (window->term != 0 && windows->draw_term != NULL) {
        windows->draw_term(windows->term_context, window, screen, x, y, width,
                           height, current);
    }
    if (window->border != 0) {
        screen_fill(screen, x + width, window->y, 1, window->height,
                    VERTICAL_LINE, current != 0 ? FG_BORDER : FG_INACTIVE,
                    current != 0 ? BG_BORDER : BG_INACTIVE);
    }
    scrollbar_draw(windows, window, screen);
    if (current != 0 && window->term == 0 && view->line >= view->top &&
        view->column >= view->left) {
        int column = x + to_int(view->column - view->left);
        int line = y + to_int(view->line - view->top);

        if (column < x + width && line < y + height) {
            paint_cursor(screen, column, line, x + width);
        }
    }
}


void
windraw_draw(const struct windows *windows, struct screen *screen)
{
    size_t count = windows_count(windows);
    size_t i;

    screen_fill(screen, 0, 0, windows->columns, windows->rows, ' ', FG_TEXT,
                BG_TEXT);
    screen_controls_clear(screen);
    if (windows->display == 0) {
        return;
    }
    for (i = 0; i < count; i++) {
        draw_window(windows, windows_at(windows, i), screen);
    }
    colordraw_windows(windows, screen);
}
