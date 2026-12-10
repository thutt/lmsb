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
 * A very small helper for the unit tests.  A check which fails is printed
 * with its place, and makes the program exit with a status that is not zero.
  */

#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>
#include <string.h>

static int failures = 0;


/* Tells whether two numbers are equal, without a test of floating point
 * numbers for equality. */
static inline int
same_number(double actual, double wanted)
{
    return actual <= wanted && actual >= wanted;
}

#define CHECK(condition)                                                  \
    do {                                                                  \
        if (!(condition)) {                                               \
            printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CHECK_TEXT(actual, expected)                                      \
    do {                                                                  \
        if (strcmp((actual), (expected)) != 0) {                          \
            printf("FAILED %s:%d: got \"%s\", wanted \"%s\"\n", __FILE__, \
                   __LINE__, (actual), (expected));                       \
            failures++;                                                   \
        }                                                                 \
    } while (0)

/*
 * Whether the result of a macro is a number for a test of C: an int, or a
 * bool, which reads as 1 for true and 0 for false.
 */
#define RESULT_IS_NUMBER(r) ((r).type == MACRO_INT || (r).type == MACRO_BOOL)

#endif
