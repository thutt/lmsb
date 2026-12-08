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

#ifndef LMSB_UNUSED_H
#define LMSB_UNUSED_H

/*
 * Tells the compiler that a parameter is not used.  A function which is
 * called through a pointer must have the parameters of the pointer's type,
 * and a C99 definition cannot leave a parameter without a name, so the name
 * is evaluated and the result discarded.  The cast to void is the only
 * way which the C standard gives for that.
 */
#define LMSB_UNUSED(name) ((void) (name))

#endif
