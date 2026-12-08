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

#ifndef LMSB_OSERR_H
#define LMSB_OSERR_H

#include <errno.h>

/*
 * Tells whether an error number says that a descriptor in the
 * non-blocking mode has nothing to give or take now.  POSIX allows two
 * names for it and lets them be the same number, which is the case on
 * Linux, so that a test of both names is flagged by -Wlogical-op there.
 */
static inline int
oserr_would_block(int error)
{
#if EAGAIN == EWOULDBLOCK
    return error == EAGAIN;
#else
    return error == EAGAIN || error == EWOULDBLOCK;
#endif
}

#endif
