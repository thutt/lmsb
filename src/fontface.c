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
 * The choice of the bold face.  See fontface.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "fontface.h"

#include <strings.h>


int
fontface_bold_usable(const char *family, const char *found, int weight)
{
    if (strcasecmp(family, found) != 0) {
        return 0;
    }

    return weight >= FONTFACE_DEMIBOLD;
}
