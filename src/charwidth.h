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
 * The number of cells which a character takes: 0 for a combining mark (and
 * for the vowels and final consonants of the Hangul letters and the two
 * zero width joiners), 2 for a character of East Asian width W or F, and 1
 * for every other.  The tables are made from the data of Unicode 15.1.  The
 * ambiguous characters of East Asian width take one cell.  Control
 * characters and tabs are not the business of this module: it gives 1.
 */

#ifndef CHARWIDTH_H
#define CHARWIDTH_H

#include <stdint.h>

int
char_width(uint32_t code);

#endif
