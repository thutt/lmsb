#!/usr/bin/env python3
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
#
# Makes the table of the keys which reach lmsb under X (worklist B17, C31)
# from the output of keys/xkeys (modes keycode and keysym) and the report of
# the window managers (keys/results/wm-report.txt).  Usage:
#
#     python3 -I keys/xkeysum.py KEYCODE-FILE KEYSYM-FILE WM-REPORT > TABLE
#
# The table has one row for each key and one column for each combination of
# Shift (S), Ctrl (C) and Alt (A).  A cell says:
#
#     .   reaches lmsb under every window manager which was surveyed
#     N   reaches lmsb, but N of the usable window managers take it
#     X   never reaches a client (the X server takes it)
#
# A second table lists what xdotool does when it sends a key by its keysym.

import re
import sys
import textwrap

COMBOS = ["-", "Shift", "Ctrl", "Alt", "Shift+Ctrl", "Shift+Alt", "Ctrl+Alt",
          "Shift+Ctrl+Alt"]
HEADS = ["-", "S", "C", "A", "SC", "SA", "CA", "SCA"]
KEYS = (["F%d" % n for n in range(1, 13)] +
        ["Home", "End", "Insert", "Delete", "PgUp", "PgDn", "Up", "Down",
         "Left", "Right", "Keypad-7", "Keypad-8", "Keypad-9", "Keypad-4",
         "Keypad-5", "Keypad-6", "Keypad-1", "Keypad-2", "Keypad-3",
         "Keypad-0", "Keypad-period", "Keypad-Enter", "Keypad-slash",
         "Keypad-star", "Keypad-minus", "Keypad-plus"])
WM_NAMES = {"Prior": "PgUp", "Next": "PgDn", "KP_7": "Keypad-7",
            "KP_8": "Keypad-8", "KP_9": "Keypad-9", "KP_4": "Keypad-4",
            "KP_5": "Keypad-5", "KP_6": "Keypad-6", "KP_1": "Keypad-1",
            "KP_2": "Keypad-2", "KP_3": "Keypad-3", "KP_0": "Keypad-0",
            "KP_Decimal": "Keypad-period", "KP_Enter": "Keypad-Enter",
            "KP_Divide": "Keypad-slash", "KP_Multiply": "Keypad-star",
            "KP_Subtract": "Keypad-minus", "KP_Add": "Keypad-plus"}
UNUSABLE = ("jwm", "i3")


def load(path):
    result = {}
    for line in open(path):
        words = line.split()
        if len(words) == 5 and words[0] == "sent":
            result[(words[1], words[2])] = words[4]
    return result


def managers(path):
    """The combinations which each usable manager takes."""
    taken = {}
    name = None
    mods = None
    for line in open(path):
        match = re.match(r"^([A-Za-z0-9]+) \(.*\)$", line.rstrip())
        if match:
            name = match.group(1)
            taken[name] = set()
            mods = None
            continue
        if name is None or name in UNUSABLE:
            continue
        match = re.match(r"^    (-|[A-Za-z+]+)\s{2,}(.*)$", line.rstrip())
        if match and (match.group(1) in COMBOS):
            mods = match.group(1)
            rest = match.group(2)
        elif mods is not None and re.match(r"^ {10,}\S", line):
            rest = line.strip()
        else:
            mods = None
            continue
        for word in rest.split():
            word = re.sub(r"\(.*\)$", "", word)
            taken[name].add((WM_NAMES.get(word, word), mods))
    return {k: v for k, v in taken.items() if k not in UNUSABLE and v}


def main():
    keycode = load(sys.argv[1])
    keysym = load(sys.argv[2])
    taken = managers(sys.argv[3])
    count = len(taken)
    print("Keys which reach lmsb under X (B17, C31)")
    print("=========================================")
    print()
    print("Made by keys/xkeysum.py from keys/xkeys (the keys as lmsb names")
    print("them, sent by the keycodes of a PC keyboard) and the survey of")
    print("%d window managers (keys/results/wm-report.txt):" % count)
    for line in textwrap.wrap(", ".join(sorted(taken)) + ".", 76):
        print(line)
    print()
    print("Key            " + " ".join("%-3s" % h for h in HEADS))
    for key in KEYS:
        cells = []
        for combo in COMBOS:
            got = keycode.get((key, combo), "?")
            if got == "none":
                cells.append("X")
            else:
                number = sum(1 for m in taken.values() if (key, combo) in m)
                cells.append("." if number == 0 else str(number))
        print("%-14s " % key + " ".join("%-3s" % c for c in cells))
    print()
    print("  .  reaches lmsb with the name of the key under every manager")
    print("  N  reaches lmsb, but N of the %d managers take the combination" %
          count)
    print("  X  never reaches a client: the X server takes it")
    print()
    print("Names which differ from the label of the key (the same under")
    print("every combination, with the modifiers in front):")
    for key in KEYS:
        base = keycode.get((key, "-"), "?")
        if base != "<%s>" % key:
            print("  %-14s is named %s" % (key, base))
    print()
    print("Sent by the name of the keysym (xdotool key NAME), which differs")
    print("from the keycode of a real keyboard for these keys (item C31).")
    print("The names which arrive are those of the keycode run plus the")
    print("Alt modifier which xdotool adds; the editor is right.  The cells")
    print("are what arrived for the keycode run / the keysym run.")
    seen = set()
    for key in KEYS:
        for combo in COMBOS:
            a = keycode.get((key, combo), "?")
            b = keysym.get((key, combo), "?")
            if a != b:
                seen.add(key)
    for key in KEYS:
        if key in seen:
            diffs = [(c, keycode[(key, c)], keysym[(key, c)])
                     for c in COMBOS
                     if keycode[(key, c)] != keysym[(key, c)]]
            print("  %-14s %d of 8 differ, as %s / %s" %
                  (key, len(diffs), diffs[0][1], diffs[0][2]))
    print()
    print("The 14 combinations of the X server: Ctrl+Alt with F1 to F12 (a")
    print("switch of the virtual terminal) and with Keypad-minus and")
    print("Keypad-plus.  Bind nothing to them.")


def unused_expect(key, combo):
    names = {"Insert": "Ins", "Delete": "Del"}
    key = names.get(key, key)
    if key.startswith("Keypad-"):
        key = {"Keypad-7": "Keypad-Home", "Keypad-8": "Keypad-Up",
               "Keypad-9": "Keypad-PgUp", "Keypad-4": "Keypad-Left",
               "Keypad-5": "Keypad-Center", "Keypad-6": "Keypad-Right",
               "Keypad-1": "Keypad-End", "Keypad-2": "Keypad-Down",
               "Keypad-3": "Keypad-PgDn", "Keypad-0": "Keypad-Ins",
               "Keypad-period": "Keypad-Del"}.get(key, key)
    mods = "" if combo == "-" else combo.replace("+", "-") + "-"
    return "<" + mods + key + ">"


main()
