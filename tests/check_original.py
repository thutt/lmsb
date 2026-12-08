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

# This program checks a tree for material of the original program (item 5 of
# the plan for the repository).  Usage:
#
#     python3 -I -B tests/check_original.py TREE [ORIGINAL-DIRECTORY]
#                                           [--list EXCLUDE-FILE]
#
# It fails when the tree holds a path of scripts/seed/EXCLUDE.txt, when a file
# names a path of the original material (the directory original, its manual,
# its disk image) or a path which is not carried (a path of that list), when
# a file names the company of the original, or when a file has a run of
# twelve words in common with a text of the manual of the original (only
# when ORIGINAL-DIRECTORY, the folder of the text files of that manual, is
# given: the manual is not in the repository).  The program prints
# the files at fault and exits with a status which is not zero if there are
# any.  Without the list of the paths which are not carried (the default is
# scripts/seed/EXCLUDE.txt of the tree) those checks are skipped.

import collections
import os
import re
import sys

BINARY = (".png", ".bundle", ".img", ".pdf", ".ttf", ".pcf", ".ico")
FORBIDDEN = (
    (re.compile(r"(?<![A-Za-z0-9_-])original/"), "names the folder original"),
    (re.compile(r"reference\.pdf|brief-3\.1\.img"), "names a file of the "
     "original"),
    (re.compile(r"Borland|Solution Systems"), "names the company of the "
     "original"),
)
RUN = 12


def excluded(root, listing):
    """Read the paths which are not carried; none when there is no list."""
    if listing is None:
        listing = os.path.join(root, "scripts", "seed", "EXCLUDE.txt")
    if not os.path.exists(listing):
        return []
    names = []
    for line in open(listing):
        line = line.strip()
        if line != "" and not line.startswith("#"):
            names.append(line)
    return names


def words(text):
    return re.findall(r"[a-z0-9']+", text.lower())


def numbers(run):
    """Count the numbers in a run: a table of numbers is a fact, not text."""
    return sum(1 for word in run if word.isdigit())


def runs_of(directory):
    table = collections.defaultdict(set)
    for name in sorted(os.listdir(directory)):
        if name.endswith(".txt"):
            w = words(open(os.path.join(directory, name),
                           errors="replace").read())
            for i in range(len(w) - RUN + 1):
                table[" ".join(w[i:i + RUN])].add(name)
    return table


def main():
    args = sys.argv[1:]
    listing = None
    if "--list" in args:
        at = args.index("--list")
        listing = args[at + 1]
        del args[at:at + 2]
    root = args[0]
    table = runs_of(args[1]) if len(args) > 1 else None
    names = excluded(root, listing)
    paths = [n for n in names if n != "scripts/seed/"]
    ref = re.compile("|".join(re.escape(p) for p in paths)) if paths else None
    bad = []
    for name in names:
        if os.path.exists(os.path.join(root, name)):
            bad.append((name, "is in the tree but is not carried"))
    for base, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d != ".git"]
        for name in files:
            path = os.path.join(base, name)
            rel = os.path.relpath(path, root)
            if name.endswith(BINARY) or rel == "tests/check_original.py":
                continue
            try:
                text = open(path, encoding="utf-8").read()
            except (UnicodeDecodeError, OSError):
                continue
            for pattern, what in FORBIDDEN:
                if pattern.search(text):
                    bad.append((rel, what))
            if ref is not None and ref.search(text):
                bad.append((rel, "names a file which is not carried: " +
                            ref.search(text).group(0)))
            if table is not None:
                w = words(text)
                n = sum(1 for i in range(len(w) - RUN + 1)
                        if " ".join(w[i:i + RUN]) in table and
                        numbers(w[i:i + RUN]) < RUN // 3)
                if n > 0:
                    bad.append((rel, "has %d runs of %d words of the manual "
                                "of the original" % (n, RUN)))
    for path, what in sorted(set(bad)):
        print("%s %s" % (path, what))
    if bad:
        print("check_original: %d files at fault" % len(set(bad)))
        sys.exit(1)
    print("check_original: no material of the original")


main()
