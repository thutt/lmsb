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
 * The primitives of the macro language for the control server and the network:
 * ide_start, ide_stop, ide_clients, remote_open, url_read, mail_list and
 * mail_fetch.  They act on the struct ide and the struct net which struct
 * macro_editor (macro_edit.h) points to.  The list, the arguments and what
 * each returns are in docs/MACRO-PRIMITIVES.txt.
 *
 * A failure is never an error of the macro: the primitive writes a message
 * (marked as an error), returns zero, and the macro goes on.
 */

#ifndef MACRO_IDE_H
#define MACRO_IDE_H

#include "macro.h"

/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it).  Returns nonzero on an error (a
 * name already registered). */
int
macro_ide_register(struct macro_engine *engine);

#endif
