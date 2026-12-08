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

# This program checks two statements of the texts about the language data
# (worklist item C143) against the data.  Usage:
#
#     python3 -I -B check_lang_texts.py SOURCE-TREE
#
# 1. A language data file which declares "bracket ( )" must not say, in its
#    own comments or in docs/LANGUAGE-DATA.txt, that the parentheses of that
#    language are not brackets (the shell declares them).
# 2. The texts must not say that the indent numbers act only in C, Pascal,
#    Lazarus and Modula-2: the engine uses them for every language which sets
#    them (tests/test_indentparams.c sets them for Java).
# The status is 1 when something differs.

import os
import re
import sys

NOT_BRACKETS = re.compile(r"[Pp]arenthes[ie]s\s+(are|is)\s+not\s+brackets")
ONLY_IN_C = re.compile(r"act\s+(on|in)\s+C,\s+Pascal,\s+Lazarus\s+and\s+"
                       r"Modula-2\s+only")
TEXTS = ("docs/LANGUAGE-DESIGN.txt", "docs/LANGUAGE-DATA.txt",
         "docs/manual/program/languages.src")


def read(path):
    with open(path, encoding="ascii") as handle:
        return handle.read()


def main(tree):
    problems = []
    data = read(os.path.join(tree, "docs/LANGUAGE-DATA.txt"))
    shell = read(os.path.join(tree, "macros/lang/shell.lang"))
    flat = re.sub(r"[#\s]+", " ", shell)
    if re.search(r"^bracket \( \)$", shell, re.M):
        if NOT_BRACKETS.search(flat):
            problems.append("shell.lang declares bracket ( ) but says that "
                            "the parentheses are not brackets")
        if re.search(r"Shell: parentheses are not brackets", data):
            problems.append("docs/LANGUAGE-DATA.txt says the parentheses of "
                            "the shell are not brackets")
        if re.search(r"not brackets \(the shell\)", re.sub(r"\s+", " ",
                                                           data)):
            problems.append("docs/LANGUAGE-DATA.txt names the shell as a "
                            "language without bracket parentheses")
    for name in TEXTS:
        text = read(os.path.join(tree, name))
        if ONLY_IN_C.search(text):
            problems.append(name + " says that the indent numbers act only "
                            "in C, Pascal, Lazarus and Modula-2")
    for problem in problems:
        print("check_lang_texts: " + problem)
    if problems:
        return 1
    print("check_lang_texts: the texts agree with the data")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: check_lang_texts.py SOURCE-TREE")
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
