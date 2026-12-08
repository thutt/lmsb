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

# This program reads the results which keymatrix.py wrote for lmsb's own window
# (keyprobe) under window managers, and writes a report.  Usage:
#
#     python3 -I keywm.py RESULT-DIRECTORY
#
# The directory holds one file WINDOW-MANAGER.txt for each manager.  For each
# file the report gives how many of the combinations of a key with Shift, Ctrl
# and Alt reach the window unchanged, which do not, and what the manager did
# with the others (the window closed, the focus lost, another window opened).
# Pure modifier keys (the last tests of a file) are listed apart.

import collections
import os
import sys
import textwrap


def read(path):
    """Return (manager, rows).  A row is (numlock, mods, key, group, result,
    detail)."""
    rows = []
    manager = "?"
    numlock = "off"
    with open(path, encoding="latin-1") as reading:
        for line in reading:
            if line.startswith("window manager:"):
                manager = line.split(":", 1)[1].strip()
                continue
            if line.startswith("numlock "):
                numlock = line.split()[1]
                continue
            words = line.split()
            if len(words) < 4 or words[3] not in (
                    "ok", "swallowed", "modifiers-changed", "closed-window"):
                continue
            rows.append((numlock, words[0], words[1], words[2], words[3],
                         " ".join(words[4:])))
    return manager, rows


def report(name, manager, rows, out):
    title = "%s (%s)" % (name, manager)
    out.write("%s\n%s\n" % (title, "-" * len(title)))
    keys = [r for r in rows if r[0] == "off" and r[3] != "modifier"]
    alone = [r for r in rows if r[3] == "modifier"]
    count = collections.Counter(r[4] for r in keys)
    out.write("  %d combinations: %d arrive unchanged, %d swallowed,\n"
              "  %d with the modifiers changed, %d closed the window\n"
              % (len(keys), count["ok"], count["swallowed"],
                 count["modifiers-changed"], count["closed-window"]))
    lost = [r for r in rows if "focus-lost" in r[5]]
    opened = [r for r in rows if "opened:" in r[5]]
    out.write("  focus lost by %d, other windows opened by %d\n"
              % (len(lost), len(opened)))

    bad = collections.defaultdict(list)
    for _, mods, key, _, result, detail in keys:
        if result != "ok":
            bad[mods].append(key if result == "swallowed" else
                             "%s(%s)" % (key, result))
    for mods in sorted(bad):
        out.write(textwrap.fill(" ".join(bad[mods]), 78,
                                initial_indent="    %-16s " % mods,
                                subsequent_indent=" " * 21) + "\n")
    if opened:
        what = sorted({"%s+%s: %s" % (r[1], r[2],
                                      r[5].split("opened:", 1)[1].strip())
                       for r in opened})
        out.write("  opened windows:\n")
        for line in what[:12]:
            out.write("    %s\n" % line[:76])
    keypad = [r for r in rows if r[3] == "keypad"]
    bad_keypad = [r for r in keypad if r[4] != "ok"]
    out.write("  keypad: %d combinations, %d not delivered\n"
              "  (every keypad key has its own keycode)\n"
              % (len(keypad), len(bad_keypad)))
    for r in alone:
        if r[4] != "ok":
            out.write("  key alone: %s %s\n" % (r[2], r[4]))
    out.write("\n")


def main():
    directory = sys.argv[1]
    for name in sorted(os.listdir(directory)):
        if name.endswith(".txt"):
            manager, rows = read(os.path.join(directory, name))
            if rows:
                report(name[:-4], manager, rows, sys.stdout)
            else:
                print("%s: no results\n" % name[:-4])


main()
