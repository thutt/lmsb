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
 * The primitives of the macro language for the loose ends of the screen: the
 * font of the window (font_names, inq_font, set_font), the names of the
 * commands (command_names), and the words of the text (see the section
 * "Words" below).  What each takes and returns is in
 * docs/MACRO-PRIMITIVES.txt.
 *
 * The font is the business of the front end, which the editor core does not
 * know.  The program fills a struct macro_ui with functions and puts it
 * into the struct macro_editor (macro_edit.h); with none, font_names gives an
 * empty list and inq_font and set_font return zero.
 */

#ifndef MACRO_UI_H
#define MACRO_UI_H

#include "macro.h"

#include <stddef.h>

struct macro_editor;

/* Called for each name of a list. */
typedef void (*macro_ui_name_function)(void *context, const char *name);

struct macro_ui {
    void *context;

    /* Calls "add" for each installed font family, sorted.  Returns zero on
     * success. */
    int (*font_names)(void *context, macro_ui_name_function add,
                      void *add_context);

    /* The family and the size in points of the font in use. */
    const char *(*font_family)(void *context);
    double (*font_size)(void *context);

    /* Use another font, draw everything again and keep the choice.  Returns
     * zero on success, and nonzero (nothing changes) if the font cannot be
     * used or the size is out of range. */
    int (*set_font)(void *context, const char *family, double size);
};


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_ui_register(struct macro_engine *engine);


/*
 * A file was read into the buffer of the view of the editor, by any way (the
 * command line, edit_file, open_buffer, create_buffer, the restore of a
 * session): give the buffer the tab stops of the language of the file, then
 * those of the key tabs::EXTENSION of the configuration, which wins.
 */
void
macro_ui_file_opened(struct macro_editor *editor);


/*
 * The names of the commands (macro_names), sorted, in a block from malloc
 * which macro_ui_free_names frees.  Returns nonzero if memory is short.
 */
int
macro_ui_call_names(const struct macro_call *call, char ***names,
                    size_t *count);


void
macro_ui_free_names(char **names, size_t count);

#endif
