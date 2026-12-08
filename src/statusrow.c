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

#define _POSIX_C_SOURCE 200809L

#include "statusrow.h"

#include "buffer.h"
#include "colors.h"
#include "conv.h"
#include "layer.h"

#include <stdio.h>
#include <string.h>

#define STATUS_FG COLOR_FG(ROLE_STATUS)
#define STATUS_BG COLOR_BG(ROLE_STATUS)
#define MESSAGE_FG COLOR_FG(ROLE_MESSAGE)
#define MESSAGE_BG COLOR_BG(ROLE_MESSAGE)
#define ERROR_FG COLOR_FG(ROLE_ERROR)
#define ERROR_BG COLOR_BG(ROLE_ERROR)


#define OVERWRITE_MARK "Ovr  "


/* The text of the position. */
static void
position_text(size_t line, size_t column, char *out, size_t size)
{
    snprintf(out, size, "Line: %zu  Col: %zu", line, column);
}


int
statusrow_position_width(size_t line, size_t column)
{
    char position[64];

    position_text(line, column, position, sizeof position);

    return layer_text_width(position) + 2;
}


/* Copy the text which fits in the given number of cells, whole characters
 * only; the result is always ended.  Returns the number of cells used. */
static int
fit_text(const char *text, int cells, char *out, size_t size)
{
    size_t length = 0;
    size_t taken = 0;
    size_t used;

    /* No more of the text is looked at than the result can hold; a text
     * which is longer is cut before the whole character at that place. */
    while (length + 1 < size && text[length] != '\0') {
        length++;
    }
    if (text[length] != '\0') {
        while (length > 0 && (text[length] & 0xc0) == 0x80) {
            length--;
        }
    }
    used = buffer_fit_columns(text, length, conv_size(cells), &taken);
    memcpy(out, text, used);
    out[used] = '\0';

    return conv_uint_to_int(taken);
}


void
statusrow_draw(struct screen *screen, int row, const char *name, int state,
               size_t line, size_t column, const struct message_line *message)
{
    char position[64];
    char numbers[48];
    char shown[PROMPT_MESSAGE + 512];
    char full[512];
    int has_message = message != NULL && message->text[0] != '\0';
    int is_error = has_message != 0 && message->is_error != 0;
    int width = screen->columns;
    int room;
    int used;

    screen_fill(screen, 0, row, width, 1, ' ', STATUS_FG, STATUS_BG);
    position_text(line, column, numbers, sizeof numbers);
    snprintf(position, sizeof position, "%s%s",
             (state & STATUS_OVERWRITE) != 0 ? OVERWRITE_MARK : "", numbers);
    room = width - layer_text_width(position) - 2;
    if (room < 0) {
        room = 0;
    }
    if (is_error != 0) {
        screen_put(screen, 0, row, '!', ERROR_FG, STATUS_BG);
    }
    snprintf(full, sizeof full, "%s%s%s",
             (state & STATUS_READ_ONLY) != 0 ? "%" : "", name,
             (state & STATUS_MODIFIED) != 0 ? "*" : "");
    used = fit_text(full, room > 1 ? room - 1 : 0, shown, sizeof shown);
    screen_text(screen, 1, row, shown, STATUS_FG, STATUS_BG);
    if (has_message != 0 && used + 3 < room) {
        int start = 1 + used + 2;

        fit_text(message->text, room - start, shown, sizeof shown);
        screen_text(screen, start, row, shown,
                    is_error != 0 ? ERROR_FG : MESSAGE_FG,
                    is_error != 0 ? ERROR_BG : MESSAGE_BG);
    }
    if (width > layer_text_width(position) + 1) {
        int at = width - layer_text_width(position) - 1;

        screen_text(screen, at, row, position, STATUS_FG, STATUS_BG);
    }
}
