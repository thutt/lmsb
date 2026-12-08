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

# This program reads the results which keymatrix.py wrote for terminals and
# writes a report on what each terminal can and cannot do for an editor.
# Usage:
#
#     python3 -I keysummary.py RESULT-DIRECTORY > report.txt
#
# The directory holds one file TERMINAL-SET.txt for each terminal and each set
# of key modes.  For each file the report lists
#
#   - the combinations which never reach the program,
#   - the combinations which send the same bytes as another combination, so
#     that the program cannot tell them apart, and
#   - how well the keypad can be told from the cursor and edit keys.

import collections
import os
import sys
import textwrap

# Each keypad key and the key of the cursor or edit cluster which it duplicates
# when NumLock is off.
KEYPAD_TWINS = [("KP_7", "Home"), ("KP_8", "Up"), ("KP_9", "Prior"),
                ("KP_4", "Left"), ("KP_6", "Right"), ("KP_1", "End"),
                ("KP_2", "Down"), ("KP_3", "Next"), ("KP_0", "Insert"),
                ("KP_Decimal", "Delete"), ("KP_Enter", "Return")]

# Combinations of a key with modifiers which Brief uses and which many
# terminals cannot tell apart.
WANTED_PAIRS = [("Tab", "Ctrl", "i"), ("Return", "Ctrl", "m"),
                ("BackSpace", "Ctrl", "h"), ("Escape", "Ctrl", "bracketleft")]


def read(path):
    """Return a list of (numlock, modifiers, key, group, result, bytes)."""
    rows = []
    numlock = "off"
    with open(path, encoding="latin-1") as reading:
        for line in reading:
            if line.startswith("numlock "):
                numlock = line.split()[1]
                continue
            words = line.split()
            if len(words) < 4 or words[3] not in ("bytes", "swallowed",
                                                  "closed"):
                continue
            data = words[4] if len(words) > 4 and words[3] == "bytes" else ""
            rows.append((numlock, words[0], words[1], words[2], words[3],
                         data.split(" ")[0]))
    return rows


def describe(rows, out, name):
    out.write("%s\n%s\n" % (name, "-" * len(name)))
    first = [r for r in rows if r[0] == "off"]

    swallowed = [r for r in first if r[4] != "bytes"]
    out.write("  never arrives: %d of %d combinations\n"
              % (len(swallowed), len(first)))
    by_key = collections.defaultdict(list)
    for _, mods, key, _, _, _ in swallowed:
        by_key[mods].append(key)
    for mods in sorted(by_key):
        out.write(textwrap.fill(" ".join(by_key[mods]), 78,
                                initial_indent="    %-16s " % mods,
                                subsequent_indent=" " * 21) + "\n")

    same = collections.defaultdict(list)
    for _, mods, key, _, result, data in first:
        if result == "bytes":
            same[data].append("%s+%s" % (mods, key) if mods != "-" else key)
    groups = [g for g in same.values() if len(g) > 1]
    out.write("  same bytes for different combinations: %d groups\n"
              % len(groups))
    for group in sorted(groups):
        out.write(textwrap.fill("  =  ".join(group), 78,
                                initial_indent="    ",
                                subsequent_indent="        ") + "\n")

    table = {(m, k): d for _, m, k, _, r, d in first if r == "bytes"}
    for state in ("off", "on"):
        keypad = {(m, k): d for n, m, k, _, r, d in rows
                  if n == state and r == "bytes" and k.startswith("KP_")}
        if not keypad:
            continue
        same_count = 0
        total = 0
        for pad, twin in KEYPAD_TWINS:
            for mods in ["-", "Shift", "Ctrl", "Alt", "Shift+Ctrl",
                         "Shift+Alt", "Ctrl+Alt", "Shift+Ctrl+Alt"]:
                if (mods, pad) in keypad and (mods, twin) in table:
                    total += 1
                    if keypad[(mods, pad)] == table[(mods, twin)]:
                        same_count += 1
        out.write("  keypad with NumLock %s: %d of %d keypad combinations\n"
                  "    send the same bytes as the matching cursor or edit "
                  "key\n" % (state, same_count, total))
    out.write("\n")


def main():
    directory = sys.argv[1]
    out = sys.stdout
    for name in sorted(os.listdir(directory)):
        if name.endswith(".txt") and "-" in name:
            describe(read(os.path.join(directory, name)), out, name[:-4])


main()
