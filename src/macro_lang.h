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
 * The primitives of the macro language for languages: the language of the
 * buffer, indent, templates, slide, comment blocks, matching of brackets,
 * the roles of a line and the list of routines.  They use the engine of
 * lang.h with the data files of macros/lang.  The list, the arguments and
 * what each returns are in docs/MACRO-PRIMITIVES.txt.
 *
 * Numbering.  The macro language counts lines and columns from ONE; lang.h
 * counts from zero.  These primitives convert.  A width of an indent is a
 * number of columns (zero for none).
 *
 * The state of the primitives (the set of languages, the language of the
 * buffer, the analysis of the buffer) lives in a struct macro_lang which the
 * first call makes and hangs on the struct macro_editor; macro_lang_release
 * frees it.
 */

#ifndef MACRO_LANG_H
#define MACRO_LANG_H

#include "lang.h"
#include "macro.h"
#include "macro_edit.h"

#include <limits.h>
#include <stddef.h>

/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it).  Returns nonzero on an error
 * (a name already registered). */
int
macro_lang_register(struct macro_engine *engine);


/* The directories which hold lang/NAME.lang files, in order (the macro
 * directories of the editor).  The languages are read again on the next
 * use. */
void
macro_lang_set_dirs(struct macro_editor *editor, char dirs[][PATH_MAX],
                    size_t count);


/* The analysis of the language of the buffer of the view, bound to the buffer
 * (the roles of its bytes), or NULL when the buffer has no language.  It
 * stays good until the next call of a primitive of the languages. */
struct lang_an *
macro_lang_analysis(struct macro_editor *editor);


/* Add a sentence to the notes which language_notes tells (a line is added
 * once).  The routine rules of session_prims use it for a bad rule. */
void
macro_lang_add_note(struct macro_editor *editor, const char *text);


/* The set of languages (read on the first call), for the drawing of the
 * text in colors.  NULL if memory is short. */
const struct lang_set *
macro_lang_languages(struct macro_editor *editor);


/*
 * A file was read into the buffer of the view (or its name changed): find
 * the language from the name of the file (a language chosen before stays),
 * and give the buffer the tab stops of the language.
 */
void
macro_lang_file_opened(struct macro_editor *editor);


/* Tell the primitives which engine runs the hooks of the languages; call
 * it once after the primitives are registered.  Without it there is no
 * hook. */
void
macro_lang_attach(struct macro_editor *editor, struct macro_engine *engine);


/* The file is about to be written: remove the trailing blanks of its lines
 * if the language of the file says so (the data trim-on-save). */
void
macro_lang_before_save(struct macro_editor *editor, struct file *file);


/* Free what the primitives keep. */
void
macro_lang_release(struct macro_editor *editor);

#endif
