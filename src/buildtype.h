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
 * The build type is a constant of the program, not a switch of the
 * preprocessor.  The build defines exactly one of LMSB_DEBUG, LMSB_RELEASE,
 * LMSB_ASAN, LMSB_TSAN and LMSB_MSAN, and this header turns it into five
 * constants which are zero or one.  Code which only a debug build runs is
 * written
 *
 *     if (lmsb_debug) { ... }
 *
 * so that a release build does not run it but still type checks it.  No
 * other test of these macros is allowed.  A release build writes nothing to
 * the terminal.
  */

#ifndef BUILDTYPE_H
#define BUILDTYPE_H

#if defined(LMSB_DEBUG)
enum { lmsb_debug = 1, lmsb_release = 0, lmsb_asan = 0, lmsb_tsan = 0,
       lmsb_msan = 0 };
#elif defined(LMSB_RELEASE)
enum { lmsb_debug = 0, lmsb_release = 1, lmsb_asan = 0, lmsb_tsan = 0,
       lmsb_msan = 0 };
#elif defined(LMSB_ASAN)
enum { lmsb_debug = 0, lmsb_release = 0, lmsb_asan = 1, lmsb_tsan = 0,
       lmsb_msan = 0 };
#elif defined(LMSB_TSAN)
enum { lmsb_debug = 0, lmsb_release = 0, lmsb_asan = 0, lmsb_tsan = 1,
       lmsb_msan = 0 };
#elif defined(LMSB_MSAN)
enum { lmsb_debug = 0, lmsb_release = 0, lmsb_asan = 0, lmsb_tsan = 0,
       lmsb_msan = 1 };
#else
#error "define one of LMSB_DEBUG, LMSB_RELEASE, LMSB_ASAN, LMSB_TSAN, LMSB_MSAN"
#endif

#endif
