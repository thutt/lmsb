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

# This program tells which of the characters lmsb needs a font has.  Usage:
#
#     python3 -I coverage.py SHOW-CHARACTERS.SH FONT ...
#
# SHOW-CHARACTERS.SH is editor/terminals/show-characters.sh, which lists the
# characters in its variables dos_low, dos_high, vt100_codes and extra_codes.
# Each FONT is a file (it contains a slash or ends in .ttf, .otf or .t1) or
# the family name of an installed font.
#
# The characters of U+2500 to U+259F (lines, boxes, blocks and shading) are
# drawn by lmsb itself, so a font need not have them; they are counted apart.

import re
import subprocess
import sys

DRAWN = range(0x2500, 0x25a0)


def codes_of(path, names):
    text = open(path, encoding="utf-8").read()
    found = set()
    for name in names:
        match = re.search(r'readonly %s="([^"]*)"' % name, text)
        if match is None:
            sys.exit("coverage: %s not found in %s" % (name, path))
        for word in match.group(1).split():
            found.add(int(word, 16))
    return sorted(found)


def charset_of(font):
    """Return (family, set of code points) for a file or installed font."""
    if "/" in font or font.endswith((".ttf", ".otf", ".t1")):
        command = ["fc-scan", "--format", "%{family}|%{charset}", font]
    else:
        command = ["fc-match", "-f", "%{family}|%{charset}", font]
    out = subprocess.run(command, capture_output=True, text=True,
                         check=True).stdout
    family, ranges = out.split("|", 1)
    points = set()
    for word in ranges.split():
        low, _, high = word.partition("-")
        points.update(range(int(low, 16), int(high or low, 16) + 1))
    return family.split(",")[0], points


def main():
    codes = codes_of(sys.argv[1], ("dos_low", "dos_high", "vt100_codes",
                                   "extra_codes"))
    dos = set(codes_of(sys.argv[1], ("dos_low", "dos_high")))
    needed = [c for c in codes if c not in DRAWN]
    print("%d characters are used; %d of them (U+2500 to U+259F) are drawn "
          "by lmsb;" % (len(codes), len(codes) - len(needed)))
    print("%d must come from the font.\n" % len(needed))
    print("%d of the characters belong to the DOS set itself; the rest are "
          "VT100\nspecials and candidate replacements.\n"
          % len([c for c in needed if c in dos]))
    print("%-30s %5s %5s %5s  %s" % ("font", "have", "lack", "DOSlk",
                                     "characters lacked"))
    for font in sys.argv[2:]:
        family, points = charset_of(font)
        lacking = [c for c in needed if c not in points]
        shown = " ".join("%04x" % c for c in lacking)
        label = family if "/" not in font else "%s (%s)" % (
            family, font.rsplit("/", 1)[1])
        print("%-30s %5d %5d %5d  %s"
              % (label[:30], len(needed) - len(lacking), len(lacking),
                 len([c for c in lacking if c in dos]), shown))
        if "/" not in font and family.lower() != font.lower():
            print("    note: %s is not installed; %s answered" % (font,
                                                                  family))


main()
