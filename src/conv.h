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

#ifndef LMSB_CONV_H
#define LMSB_CONV_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * The conversions between signed and unsigned types which -Wsign-conversion
 * flags.  They are the only place of the program which converts a sign with
 * a cast, so that every other file says what it means in a function name.
 * A negative value which is converted to an unsigned type gives zero (the
 * value which no length or count can be below) and a value which is too
 * large for the signed type gives its maximum.  The functions take an
 * int64_t, so that an int, a long, a ssize_t and the difference of two
 * pointers are all converted by a widening which changes no value.
 */

static inline size_t
conv_size(int64_t value)
{
    if (value < 0) {
        return 0;
    }

    return (size_t) value;
}


/*
 * The conversions which keep the low bits of the value, as the cast of
 * the C language does: the number is read as 64 bits of two's complement
 * and the bits which do not fit are dropped.  The masks tell the compiler
 * that no value is lost.
 */
static inline uint64_t
conv_u64(int64_t value)
{
    uint64_t bits;

    memcpy(&bits, &value, sizeof bits);

    return bits;
}


static inline unsigned long
conv_ulong(int64_t value)
{
    return conv_u64(value);
}


static inline unsigned char
conv_uchar(int64_t value)
{
    unsigned char result = conv_u64(value) & 0xffu;

    return result;
}


static inline unsigned short
conv_ushort(int64_t value)
{
    unsigned short result = conv_u64(value) & 0xffffu;

    return result;
}


static inline char
conv_char(int64_t value)
{
    unsigned char byte = conv_uchar(value);
    char result;

    memcpy(&result, &byte, sizeof result);

    return result;
}


/* Widening conversions, which change no value and need no cast. */
static inline long
conv_long(int64_t value)
{
    long result = value;

    return result;
}


static inline long long
conv_ll(int64_t value)
{
    long long result = value;

    return result;
}


static inline unsigned long long
conv_ull(int64_t value)
{
    if (value < 0) {
        return 0;
    }

    return (unsigned long long) value;
}


static inline unsigned int
conv_uint(int64_t value)
{
    if (value < 0) {
        return 0;
    }

    if (value > (int64_t) UINT32_MAX) {
        return UINT32_MAX;
    }

    return (unsigned int) value;
}


static inline int
conv_int(int64_t value)
{
    if (value < INT_MIN) {
        return INT_MIN;
    }

    if (value > INT_MAX) {
        return INT_MAX;
    }

    return (int) value;
}


static inline int
conv_uint_to_int(uint64_t value)
{
    if (value > (uint64_t) INT_MAX) {
        return INT_MAX;
    }

    return (int) value;
}


static inline double
conv_double(int64_t value)
{
    return (double) value;
}


static inline int64_t
conv_i64(uint64_t value)
{
    if (value > (uint64_t) INT64_MAX) {
        return INT64_MAX;
    }

    return (int64_t) value;
}


/*
 * The same eight bits read as a signed or as an unsigned number.  The
 * bytes are copied, so that no cast and no overflow is involved.
 */
static inline unsigned char
conv_byte(char value)
{
    unsigned char result;

    memcpy(&result, &value, sizeof result);

    return result;
}


static inline int64_t
conv_bits_to_i64(uint64_t bits)
{
    int64_t result;

    memcpy(&result, &bits, sizeof result);

    return result;
}


static inline uint64_t
conv_i64_to_bits(int64_t number)
{
    uint64_t result;

    memcpy(&result, &number, sizeof result);

    return result;
}

#endif
