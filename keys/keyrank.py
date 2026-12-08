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

# This program ranks terminals by the keys which they hand to a program.  It
# reads the files which keymatrix.py wrote.  Usage:
#
#     python3 -I keyrank.py RESULT-DIRECTORY
#
# For each terminal and each set of key modes it counts
#
#   delivered   the key combinations (out of the whole matrix) which reach the
#               program at all,
#   distinct    the different byte strings among them, which is the number of
#               key combinations the program can tell apart, and
#   keypad      the keypad combinations (NumLock off) which send bytes that
#               differ from the matching cursor or edit key.
#
# Of the sets of key modes, the one with the most distinct combinations
# counts for the terminal.  Terminals are listed from the best to the worst.

import os
import sys

TWINS = [("KP_7", "Home"), ("KP_8", "Up"), ("KP_9", "Prior"),
         ("KP_4", "Left"), ("KP_6", "Right"), ("KP_1", "End"),
         ("KP_2", "Down"), ("KP_3", "Next"), ("KP_0", "Insert"),
         ("KP_Decimal", "Delete"), ("KP_Enter", "Return")]
MODS = ["-", "Shift", "Ctrl", "Alt", "Shift+Ctrl", "Shift+Alt", "Ctrl+Alt",
        "Shift+Ctrl+Alt"]


def read(path):
    rows = []
    numlock = "off"
    with open(path, encoding="latin-1") as reading:
        for line in reading:
            if line.startswith("numlock "):
                numlock = line.split()[1]
                continue
            words = line.split()
            if len(words) >= 4 and words[3] in ("bytes", "swallowed",
                                                "closed"):
                data = words[4] if words[3] == "bytes" and len(words) > 4 \
                    else ""
                rows.append((numlock, words[0], words[1], words[2], words[3],
                             data))
    return rows


def measure(rows):
    off = [r for r in rows if r[0] == "off" and r[3] != "modifier"]
    delivered = [r for r in off if r[4] == "bytes"]
    distinct = len({r[5] for r in delivered})
    table = {(r[1], r[2]): r[5] for r in delivered}
    apart = 0
    total = 0
    for pad, twin in TWINS:
        for mods in MODS:
            if (mods, pad) in table and (mods, twin) in table:
                total += 1
                if table[(mods, pad)] != table[(mods, twin)]:
                    apart += 1
    return len(off), len(delivered), distinct, apart, total


def main():
    best = {}
    for name in sorted(os.listdir(sys.argv[1])):
        if not name.endswith(".txt") or "-" not in name:
            continue
        stem = name[:-4]
        terminal, mode = stem.rsplit("-", 1)
        rows = read(os.path.join(sys.argv[1], name))
        if len(rows) < 100:
            print("skipped %s: only %d results" % (stem, len(rows)))
            continue
        figures = measure(rows)
        print("%-15s %-12s delivered %3d of %d  distinct %3d  "
              "keypad apart %2d of %2d"
              % (terminal, mode, figures[1], figures[0], figures[2],
                 figures[3], figures[4]))
        if terminal not in best or figures[2] > best[terminal][1][2]:
            best[terminal] = (mode, figures)
    print()
    print("Best set of modes for each terminal, best terminal first:")
    ranked = sorted(best.items(), key=lambda item: (-item[1][1][2],
                                                    -item[1][1][1]))
    for place, (terminal, (mode, f)) in enumerate(ranked, 1):
        print("%2d  %-15s %-12s distinct %3d  delivered %3d of %d  "
              "keypad apart %2d of %2d"
              % (place, terminal, mode, f[2], f[1], f[0], f[3], f[4]))


main()
