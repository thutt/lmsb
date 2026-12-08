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

/*
 * More primitives for the colors, and the overrides of the roles.  The
 * primitives of macro_config.c set a role from a color given as text; these
 * serve the commands colorcmd::color and colorcmd::scheme (macros/
 * colorcmd.cb): a role from the DOS color numbers of BRIEF, the styles of the
 * roles, and the list of the schemes in the macro path.  The design is in
 * docs/COLOR-DESIGN.txt.
 *
 * An override is a role which a person set with the command Color.  It is
 * kept in the configuration as the key colors::role::NAME (docs/CONFIG-
 * FORMAT.txt), applied after the scheme is read at the start, and taken away
 * (set to "none") when another scheme is chosen, because a scheme sets every
 * role.
 */

#ifndef MACRO_COLORS2_H
#define MACRO_COLORS2_H

#include "macro.h"
#include "macro_config.h"

#include <stddef.h>

#define COLORS2_SCHEMES_MAX 64


/* Register the primitives.  Returns nonzero on an error. */
int
macro_colors2_register(struct macro_engine *engine);


/*
 * Apply the keys colors::role::NAME of the configuration to the scheme of the
 * environment.  A key with a bad role or a bad value is skipped.  Returns the
 * number of keys skipped; "message" holds a sentence for the first.
 */
size_t
macro_colors2_apply(struct session_env *env, char *message, size_t size);


/* Set every override of the configuration to "none".  Returns how many were
 * set. */
size_t
macro_colors2_clear(struct session_env *env);


/*
 * The names of the schemes: "default" first, then the files NAME.scheme of
 * the directories "schemes" of the macro directories, each name once, in
 * order.  Returns the number of names (at most COLORS2_SCHEMES_MAX).
 */
size_t
macro_colors2_schemes(const struct session_env *env,
                      char (*names)[COLORS_NAME_MAX]);

#endif
