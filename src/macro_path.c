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
 * The primitives for the current directory; see macro_path.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_path.h"

#include "complete.h"
#include "macro_dir.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


/*
 * inq_cwd (out text): put the current directory into the variable.  Returns
 * 1, or 0 when the directory cannot be found (it was removed, say); the
 * variable is then not changed.
 */
static int
prim_inq_cwd(struct macro_call *call)
{
    char directory[PATH_MAX];

    macro_dir_clear_error();
    if (getcwd(directory, sizeof directory) == NULL) {
        macro_dir_set_error(".", errno);

        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 0, directory) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/*
 * set_cwd (path): make the directory the current one.  A tilde and the
 * variables of the path are expanded as in a prompt.  Returns 1, or 0 with
 * the reason in inq_dir_error when the path is not a directory or cannot be
 * entered.
 */
static int
prim_set_cwd(struct macro_call *call)
{
    const char *path = macro_arg_string(call, 0);
    char expanded[PATH_MAX];

    macro_dir_clear_error();
    if (path[0] == '\0') {
        macro_dir_set_error("(empty)", ENOENT);

        return macro_return_bool(call, false);
    }
    if (complete_expand(path, expanded, sizeof expanded) != 0) {
        macro_dir_set_error(path, ENAMETOOLONG);

        return macro_return_bool(call, false);
    }
    if (chdir(expanded) != 0) {
        macro_dir_set_error(expanded, errno);

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/*
 * path_expand (text, out expanded): expand a leading tilde and the variables
 * of the text as a prompt does.  A tilde whose home is not known and a
 * variable which is not set stay as they are.  Returns true, or false when the
 * result is too long (the variable is then not changed).
 */
static int
prim_path_expand(struct macro_call *call)
{
    char expanded[PATH_MAX];

    if (complete_expand(macro_arg_string(call, 0), expanded,
                        sizeof expanded) != 0) {
        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 1, expanded) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "inq_cwd", "S", prim_inq_cwd },
    { "path_expand", "sS", prim_path_expand },
    { "set_cwd", "s", prim_set_cwd }
};


int
macro_path_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
