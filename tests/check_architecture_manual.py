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

# This program checks the manual of the architecture (worklist item C117q).
# Usage:
#
#     python3 -I -B check_architecture_manual.py SOURCE-TREE
#     python3 -I -B check_architecture_manual.py --selftest
#
# The manual is docs/manual/program/architecture.src.  The program fails
# (status 1) unless
#
#   A1  every file src/NAME.c is named in the manual, as {c:NAME.c} or
#       {c:src/NAME.c};
#   A2  every file that the manual names exists: a name of the form NAME.c
#       or NAME.h is a file of src, and a word of the program font that
#       begins with src/, docs/, tests/, scripts/ or macros/ is a path of the
#       tree (a word with NAME or a star in it is a pattern and is skipped);
#   A3  every check tests/NAME.py that the manual names is run by
#       scripts/lmsb-build.
#
# The selftest makes a small tree for each rule and shows that the rule
# fails on it.

import os
import re
import sys
import tempfile

MANUAL = os.path.join("docs", "manual", "program", "architecture.src")
FONT = re.compile(r"\{c:((?:[^{}]|\{\{|\}\})*)\}")
SOURCE_NAME = re.compile(r"^(?:src/)?([A-Za-z0-9_]+\.[ch])$")
TREE_PATH = re.compile(r"^(?:src|docs|tests|scripts|macros)/")
CHECK = re.compile(r"\btests/[A-Za-z0-9_]+\.py\b")


def read(path):
    """Return the text of a file."""
    with open(path, encoding="utf-8") as handle:
        return handle.read()


def words(text):
    """Return the words of the program font of a text."""
    found = []
    for item in FONT.findall(text):
        found.extend(item.split())
    return found


def check(tree):
    """Return the list of the problems of the manual of a source tree."""
    problems = []
    path = os.path.join(tree, MANUAL)
    if not os.path.isfile(path):
        return ["A1 %s: the manual does not exist" % MANUAL]
    named = words(read(path))
    sources = sorted(name for name in os.listdir(os.path.join(tree, "src"))
                     if name.endswith(".c"))
    named_sources = set()
    for word in named:
        match = SOURCE_NAME.match(word)
        if match is not None:
            named_sources.add(match.group(1))
    for name in sources:
        if name not in named_sources:
            problems.append("A1 %s: the file src/%s is not named"
                            % (MANUAL, name))
    build = os.path.join(tree, "scripts", "lmsb-build")
    runs = set(CHECK.findall(read(build))) if os.path.isfile(build) else set()
    for word in sorted(set(named)):
        if "NAME" in word or "*" in word:
            continue
        match = SOURCE_NAME.match(word)
        if match is not None:
            if not os.path.isfile(os.path.join(tree, "src", match.group(1))):
                problems.append("A2 %s: the file src/%s does not exist"
                                % (MANUAL, match.group(1)))
        elif TREE_PATH.match(word) is not None:
            if not os.path.exists(os.path.join(tree, word.rstrip("/"))):
                problems.append("A2 %s: the file %s does not exist"
                                % (MANUAL, word))
        if CHECK.fullmatch(word) is not None and word not in runs:
            problems.append("A3 %s: lmsb-build does not run %s"
                            % (MANUAL, word))
    return problems


def sample_tree(root, sources, text, build="tests/check_x.py"):
    """Make a small tree with the given sources, manual text and build."""
    for directory in ("src", "docs/manual/program", "scripts", "tests"):
        os.makedirs(os.path.join(root, *directory.split("/")))
    for name in sources:
        with open(os.path.join(root, "src", name), "w") as handle:
            handle.write("int x;\n")
    with open(os.path.join(root, "tests", "check_x.py"), "w") as handle:
        handle.write("\n")
    with open(os.path.join(root, MANUAL), "w") as handle:
        handle.write(text)
    with open(os.path.join(root, "scripts", "lmsb-build"), "w") as handle:
        handle.write("python3 -I -B ${source_tree}/%s\n" % build)


GOOD = ("{c:a.c} and {c:b.c} are in {c:src/a.h}.  The check is "
        "{c:tests/check_x.py}.  A pattern is {c:macros/NAME.cb}.\n")


def selftest():
    """Show that each rule can fail: a tree made for it is reported."""
    failed = 0
    with tempfile.TemporaryDirectory() as base:
        good = os.path.join(base, "good")
        sample_tree(good, ["a.c", "b.c", "a.h"], GOOD)
        if check(good) != []:
            print("selftest: a good tree is reported: %s" % check(good))
            failed += 1
        cases = {
            "A1": (["a.c", "b.c", "a.h", "c.c"], GOOD, "tests/check_x.py"),
            "A2": (["a.c", "b.c"], GOOD, "tests/check_x.py"),
            "A2b": (["a.c", "b.c", "a.h"],
                    GOOD + "See {c:docs/MISSING.txt}.\n", "tests/check_x.py"),
            "A3": (["a.c", "b.c", "a.h"], GOOD, "tests/other.py"),
        }
        for rule, (sources, text, build) in sorted(cases.items()):
            root = os.path.join(base, rule)
            sample_tree(root, sources, text, build)
            if not any(line.startswith(rule[:2] + " ")
                       for line in check(root)):
                print("selftest: rule %s did not fail" % rule)
                failed += 1
        root = os.path.join(base, "none")
        os.makedirs(os.path.join(root, "src"))
        if not any(line.startswith("A1 ") for line in check(root)):
            print("selftest: a missing manual was not reported")
            failed += 1
    if failed != 0:
        return 1
    print("check_architecture_manual selftest: every rule fails on its "
          "sample")
    return 0


def main(argv):
    """Check the manual of a source tree, or run the selftest."""
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        print("usage: check_architecture_manual.py SOURCE-TREE | --selftest")
        return 2
    problems = check(argv[1])
    for line in problems:
        print(line)
    if problems:
        print("check_architecture_manual: %d problem(s)" % len(problems))
        return 1
    count = len([n for n in os.listdir(os.path.join(argv[1], "src"))
                 if n.endswith(".c")])
    print("check_architecture_manual: all %d source files are named and "
          "every file named exists" % count)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
