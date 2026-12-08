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

# This program takes the examples out of the Macro Language Guide, so that
# tests/test_guide.c can compile and run them.  Usage:
#
#     python3 -I -B guide_extract.py GUIDE DIRECTORY
#
# An example is a line of two blanks, a name and an extension in square
# brackets, and then the lines which are indented by six blanks (an empty
# line may stand inside it).  The extensions are cb (a module, which must be
# called by the name of the file), expect (what the test does with the
# module, see the guide), lang (a language file), scheme (a color scheme) and
# keys (a key table).  Each is written to the directory as NAME.cb,
# NAME.expect, lang/NAME.lang, schemes/NAME.scheme and keytables/NAME.keys.
# The program prints "examples: N modules, M expected" and exits with status
# 1 and a message when a name is used twice, an expect has no module, a module
# has another name than its file, or a line of the guide is too long, has a
# tab or is not ASCII.

import os
import re
import sys

MARKER = re.compile(r"^  \[([A-Za-z][A-Za-z0-9_]*)\.(cb|expect|lang|scheme|"
                    r"keys)\]$")
PLACES = {"cb": "", "expect": "", "lang": "lang", "scheme": "schemes",
          "keys": "keytables"}


def fail(text):
    sys.stderr.write("guide_extract: " + text + "\n")
    sys.exit(1)


def main():
    if len(sys.argv) != 3:
        fail("usage: guide_extract.py GUIDE DIRECTORY")
    with open(sys.argv[1], encoding="ascii") as handle:
        lines = handle.read().split("\n")
    for number, line in enumerate(lines, 1):
        if len(line) > 80:
            fail("line %d is longer than 80 columns" % number)
        if "\t" in line:
            fail("line %d has a tab" % number)
    found = {}
    at = 0
    while at < len(lines):
        match = MARKER.match(lines[at])
        at += 1
        if not match:
            continue
        name, ext = match.group(1), match.group(2)
        if (name, ext) in found:
            fail("the example %s.%s is given twice" % (name, ext))
        body = []
        while at < len(lines) and (lines[at].startswith("      ") or
                                   lines[at] == ""):
            body.append(lines[at][6:])
            at += 1
        while body and body[-1] == "":
            body.pop()
        if not body:
            fail("the example %s.%s is empty" % (name, ext))
        found[(name, ext)] = "\n".join(body) + "\n"
    modules = 0
    expected = 0
    for (name, ext), text in sorted(found.items()):
        if ext == "expect":
            if (name, "cb") not in found:
                fail("%s.expect has no %s.cb" % (name, name))
            expected += 1
        if ext == "cb":
            modules += 1
            if not re.search(r"^module " + name + r" \{", text, re.M):
                fail("%s.cb does not hold the module %s" % (name, name))
        place = os.path.join(sys.argv[2], PLACES[ext])
        os.makedirs(place, exist_ok=True)
        with open(os.path.join(place, name + "." + ext), "w",
                  encoding="ascii") as handle:
            handle.write(text)
    if modules == 0:
        fail("the guide has no example")
    print("examples: %d modules, %d expected" % (modules, expected))


main()
