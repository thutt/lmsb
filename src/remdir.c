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


#define _XOPEN_SOURCE 700

#include "remdir.h"
#include "conv.h"

#include <string.h>
#include <unistd.h>

static struct net *current;


int
remdir_present(const char *path)
{
    return remote_is_name(path) != 0 || access(path, F_OK) == 0;
}


void
remdir_set_net(struct net *net)
{
    current = net;
}


int
remdir_ready(void)
{
    return current != NULL;
}


size_t
remdir_prefix(const char *name)
{
    const char *colon;

    if (remote_is_name(name) == 0) {
        return 0;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        return 0;
    }

    return conv_size(colon - name) + 1;
}
