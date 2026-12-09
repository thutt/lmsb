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
 * The primitive of the help system which a macro cannot do: the command which
 * ran before the one which runs now, see macro_help.h.  The topics, the
 * search and the pages are the macro module helpdata.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_help.h"

#include "macro_vm.h"

#include <stdio.h>

#define PRIOR_SIZE 400

static char prior[PRIOR_SIZE];


void
macro_help_set_prior(const char *command)
{
    snprintf(prior, sizeof prior, "%s", command);
}


static int
prim_inq_prior_command(struct macro_call *call)
{
    return macro_return_string(call, prior);
}


static const struct macro_primitive primitives[] = {
    { "inq_prior_command", "", prim_inq_prior_command }
};


int
macro_help_register(struct macro_engine *engine)
{
    prior[0] = '\0';

    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
