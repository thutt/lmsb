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
 * Unit test of the conversion functions of src/conv.h: the values at the
 * edges of every type, which no other test reaches.
 */

#include "check.h"
#include "conv.h"

#include <limits.h>

static void
test_to_unsigned(void)
{
    CHECK(conv_size(-1) == 0);
    CHECK(conv_size(INT64_MIN) == 0);
    CHECK(conv_size(0) == 0);
    CHECK(conv_size(5) == 5);
    CHECK(conv_size(INT64_MAX) == UINT64_C(0x7fffffffffffffff));

    CHECK(conv_ull(-1) == 0);
    CHECK(conv_ull(0) == 0);
    CHECK(conv_ull(7) == 7);
    CHECK(conv_ull(INT64_MAX) == UINT64_C(0x7fffffffffffffff));

    CHECK(conv_uint(-5) == 0);
    CHECK(conv_uint(0) == 0);
    CHECK(conv_uint(0x12345) == 0x12345u);
    CHECK(conv_uint(UINT32_MAX) == UINT32_MAX);
    CHECK(conv_uint(INT64_C(1) + UINT32_MAX) == UINT32_MAX);
    CHECK(conv_uint(INT64_MAX) == UINT32_MAX);
}


static void
test_bits(void)
{
    CHECK(conv_u64(-1) == UINT64_MAX);
    CHECK(conv_u64(0) == 0);
    CHECK(conv_u64(5) == 5);
    CHECK(conv_u64(INT64_MIN) == UINT64_C(0x8000000000000000));
    CHECK(conv_ulong(-1) == ULONG_MAX);
    CHECK(conv_ulong(9) == 9);

    CHECK(conv_bits_to_i64(UINT64_MAX) == -1);
    CHECK(conv_bits_to_i64(UINT64_C(0x8000000000000000)) == INT64_MIN);
    CHECK(conv_bits_to_i64(UINT64_C(0x7fffffffffffffff)) == INT64_MAX);
    CHECK(conv_bits_to_i64(5) == 5);
    CHECK(conv_i64_to_bits(-1) == UINT64_MAX);
    CHECK(conv_i64_to_bits(INT64_MIN) == UINT64_C(0x8000000000000000));
    CHECK(conv_i64_to_bits(INT64_MAX) == UINT64_C(0x7fffffffffffffff));
    CHECK(conv_i64_to_bits(5) == 5);
}


static void
test_to_signed(void)
{
    CHECK(conv_i64(0) == 0);
    CHECK(conv_i64(9) == 9);
    CHECK(conv_i64(UINT64_C(0x7fffffffffffffff)) == INT64_MAX);
    CHECK(conv_i64(UINT64_C(0x8000000000000000)) == INT64_MAX);
    CHECK(conv_i64(UINT64_MAX) == INT64_MAX);

    CHECK(conv_int(0) == 0);
    CHECK(conv_int(-3) == -3);
    CHECK(conv_int(INT_MAX) == INT_MAX);
    CHECK(conv_int(INT_MIN) == INT_MIN);
    CHECK(conv_int(INT64_C(1) + INT_MAX) == INT_MAX);
    CHECK(conv_int(INT64_C(-1) + INT_MIN) == INT_MIN);
    CHECK(conv_int(INT64_MAX) == INT_MAX);
    CHECK(conv_int(INT64_MIN) == INT_MIN);

    CHECK(conv_uint_to_int(0) == 0);
    CHECK(conv_uint_to_int(5) == 5);
    CHECK(conv_uint_to_int(INT_MAX) == INT_MAX);
    CHECK(conv_uint_to_int(UINT64_C(1) + INT_MAX) == INT_MAX);
    CHECK(conv_uint_to_int(UINT64_MAX) == INT_MAX);

    CHECK(conv_long(-4) == -4);
    CHECK(conv_ll(-4) == -4);
    CHECK(conv_ll(INT64_MAX) == INT64_MAX);
    CHECK(same_number(conv_double(3), 3.0));
    CHECK(same_number(conv_double(-2), -2.0));
}


static void
test_bytes(void)
{
    char all[3];

    all[0] = 'A';
    all[1] = conv_char(0xe9);
    all[2] = conv_char(-1);
    CHECK(conv_byte(all[0]) == 0x41);
    CHECK(conv_byte(all[1]) == 0xe9);
    CHECK(conv_byte(all[2]) == 0xff);
    CHECK(conv_byte('\0') == 0);
    CHECK(conv_byte(conv_char(0x80)) == 0x80);
    CHECK(conv_char(65) == 'A');
    CHECK(conv_char(0x141) == 'A');

    CHECK(conv_uchar(0x1ff) == 0xff);
    CHECK(conv_uchar(-1) == 0xff);
    CHECK(conv_uchar(0x80) == 0x80);
    CHECK(conv_uchar(0x41) == 0x41);
    CHECK(conv_uchar(0x100) == 0);
    CHECK(conv_ushort(0x1ffff) == 0xffff);
    CHECK(conv_ushort(-1) == 0xffff);
    CHECK(conv_ushort(0x8000) == 0x8000);
    CHECK(conv_ushort(0x10000) == 0);
}


int
main(void)
{
    test_to_unsigned();
    test_bits();
    test_to_signed();
    test_bytes();
    if (failures != 0) {
        printf("%d checks failed\n", failures);
    } else {
        printf("test_conv: all checks passed\n");
    }

    return failures != 0;
}
