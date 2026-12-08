# Copyright (c) 2026 Logic Magicians Software
#
# lmsb is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free
# Software Foundation, either version 3 of the License, or (at your option)
# any later version.
#
# lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
# WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
# FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
# details.
#
# You should have received a copy of the GNU General Public License along
# with lmsb.  If not, see <https://www.gnu.org/licenses/>.

# This program makes src/x11colors.c, the table of the names of colors of the
# X Window System, from the file rgb.txt of an X installation.  Usage:
#
#     python3 -I -B scripts/mkx11colors.py /usr/share/X11/rgb.txt \
#         src/x11colors.c
#
# A name is written in lower case without blanks ("light salmon" becomes
# "lightsalmon"), and a name which comes twice is kept once.  The table is
# sorted by name.  Of the names of one color, the shortest one is the one
# which lmsb shows (the first in the alphabet when two are as short), so
# that #ff0000 is "red" and not "red1", and #bebebe is "gray".

import sys

HEADER = """/*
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
 * The names of colors of the X Window System.  This file is made by
 * scripts/mkx11colors.py from rgb.txt; do not edit it.  See x11colors.h.
 */

#include "x11colors.h"

const struct x11_color x11_colors[] = {
"""


def main():
    if len(sys.argv) != 3:
        sys.stderr.write("usage: mkx11colors.py RGB.TXT OUTPUT\n")
        return 1
    colors = {}
    for line in open(sys.argv[1], encoding="ascii", errors="replace"):
        if line.startswith("!") or line.strip() == "":
            continue
        words = line.split()
        red, green, blue = (int(word) for word in words[:3])
        name = "".join(words[3:]).lower()
        colors.setdefault(name, (red, green, blue))
    best = {}
    for name in sorted(colors):
        rgb = colors[name]
        if rgb not in best or len(name) < len(best[rgb]):
            best[rgb] = name
    out = [HEADER]
    for name in sorted(colors):
        red, green, blue = colors[name]
        flag = 1 if best[colors[name]] == name else 0
        out.append('    { "%s", %d, %d, %d, %d },\n' %
                   (name, red, green, blue, flag))
    out.append("};\n\n\nconst unsigned x11_color_count = %d;\n" % len(colors))
    open(sys.argv[2], "w", encoding="ascii").write("".join(out))
    return 0


sys.exit(main())
