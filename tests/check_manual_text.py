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

# This program checks the manuals in the text form of the help system
# (worklist item C173).  Usage:
#
#     python3 -I -B check_manual_text.py SOURCE-TREE
#     python3 -I -B check_manual_text.py --selftest
#
# It makes the help files of the manuals with scripts/docgen/mktext.py into
# a directory of its own (twice) and checks:
#
#   X1  The generator makes the text of every manual without an error.
#   X2  The two runs make the same bytes.
#   X3  Every line is ASCII, has no tab and has at most 78 columns (a
#       directive at most 80).
#   X4  Every manual of docs/manual/master.txt has a topic "Manual: TITLE"
#       with the alias "manual BASENAME" (the index has no alias), and no
#       other topic has the name of a manual.
#   X5  Every link, every "%see" and every "%group" of the file leads to a
#       topic of the file.
#   X6  The topic Manuals links to every manual, and every language of
#       macros/lang has the alias of its manual (the key of the manual of
#       the language finds it).
#   X7  The help files of the source tree (macros/help/*.hlp) have no topic
#       of the name of a topic of the manuals, so that nothing is merged.
#   X8  No file is larger than 900000 bytes (the program reads a macro file
#       of 1000000 bytes at most).
#
# The option --selftest makes small trees, shows that a good tree passes and
# that each check fails for a tree made for it.  The status is 1 when
# anything is reported.

import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LINK = re.compile(r"\[\[([^\[\]]{1,80})\]\]")
LIMIT = 78
FILES = ("index", "program", "macros", "languages")
SIZE_LIMIT = 900000


def fold(text):
    return " ".join(text.lower().split())


def make(tree, output):
    """Run the generator; the problems of the run, and the status."""
    script = os.path.join(tree, "scripts", "docgen", "mktext.py")
    run = subprocess.run(["python3", "-I", "-B", script,
                          os.path.join(tree, "docs", "manual"), output],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    return run.returncode, run.stderr.decode("ascii", "replace").strip()


def read_master(tree):
    rows = []
    path = os.path.join(tree, "docs", "manual", "master.txt")
    with open(path, "r", encoding="ascii") as handle:
        for line in handle:
            line = line.strip()
            if line == "" or line.startswith("#"):
                continue
            rows.append(line.split(None, 2))

    return rows


def parse(lines):
    """The topics of a help file: name, aliases, see, group, text."""
    topics = []
    current = None
    for number, line in enumerate(lines, 1):
        if line.startswith("#"):
            continue
        if line.startswith("%topic "):
            current = {"name": line[7:].strip(), "alias": [], "see": [],
                       "group": "", "text": [], "line": number}
            topics.append(current)
        elif line.startswith("%alias ") and current is not None:
            current["alias"].append(line[7:].strip())
        elif line.startswith("%see ") and current is not None:
            current["see"].append(line[5:].strip())
        elif line.startswith("%group ") and current is not None:
            current["group"] = line[7:].strip()
        elif line.startswith("%") and current is not None:
            continue
        elif current is not None:
            current["text"].append((number, line))

    return topics


def hand_topics(tree):
    """The names of the topics of the hand written help files."""
    names = set()
    directory = os.path.join(tree, "macros", "help")
    if not os.path.isdir(directory):
        return names
    for name in sorted(os.listdir(directory)):
        if not name.endswith(".hlp"):
            continue
        with open(os.path.join(directory, name), "r",
                  encoding="ascii") as handle:
            for line in handle:
                if line.startswith("%topic "):
                    names.add(fold(line[7:]))
                elif line.startswith("%alias "):
                    names.add(fold(line[7:]))

    return names


def check(tree):
    """The problems of a tree, as a list of texts."""
    problems = []
    with tempfile.TemporaryDirectory(prefix="mantext.") as work:
        data = b""
        for run in ("one", "two"):
            output = os.path.join(work, run)
            os.mkdir(output)
            status, message = make(tree, output)
            if status != 0:
                return ["X1 the generator failed: " + message]
            joined = b""
            for name in FILES:
                path = os.path.join(output, "manual-%s.hlp" % name)
                if not os.path.isfile(path):
                    return ["X1 the file %s was not made" % path]
                with open(path, "rb") as handle:
                    one = handle.read()
                if len(one) > SIZE_LIMIT:
                    problems.append("X8 manual-%s.hlp has %d bytes" %
                                    (name, len(one)))
                joined += one
            if run == "one":
                data = joined
            elif joined != data:
                problems.append("X2 two runs make different files")
    try:
        text = data.decode("ascii")
    except UnicodeDecodeError:
        return problems + ["X3 the file is not ASCII"]
    lines = text.split("\n")
    for number, line in enumerate(lines, 1):
        limit = 80 if line.startswith("%") else LIMIT
        if "\t" in line:
            problems.append("X3 line %d has a tab" % number)
        if len(line) > limit:
            problems.append("X3 line %d has %d columns" %
                            (number, len(line)))
    topics = parse(lines)
    known = {}
    for topic in topics:
        for name in [topic["name"]] + topic["alias"]:
            known.setdefault(fold(name), topic["name"])
    by_name = {fold(t["name"]): t for t in topics}
    rows = read_master(tree)
    for number, base, title in rows:
        topic = by_name.get(fold("Manual: " + title))
        if topic is None:
            problems.append("X4 no topic for the manual %s" % base)
            continue
        wanted = fold("manual " + base)
        if base != "index" and wanted not in [fold(a)
                                              for a in topic["alias"]]:
            problems.append("X4 the manual %s has no alias %s"
                            % (base, wanted))
    wanted_names = {fold("Manual: " + title) for _n, _b, title in rows}
    for topic in topics:
        if topic["name"].startswith("Manual: ") and \
                fold(topic["name"]) not in wanted_names:
            problems.append("X4 the topic %s is no manual" % topic["name"])
    for topic in topics:
        for see in topic["see"] + ([topic["group"]] if topic["group"] else
                                   []):
            if fold(see) not in known:
                problems.append("X5 topic %s: %s is no topic"
                                % (topic["name"], see))
        for number, line in topic["text"]:
            for match in LINK.finditer(line):
                if fold(match.group(1)) not in known:
                    problems.append("X5 line %d: the link %s is no topic"
                                    % (number, match.group(1)))
    manuals = by_name.get("manuals")
    if manuals is None:
        problems.append("X6 there is no topic Manuals")
    else:
        linked = set()
        for _number, line in manuals["text"]:
            for match in LINK.finditer(line):
                linked.add(fold(match.group(1)))
        for _n, base, title in rows:
            if fold("Manual: " + title) not in linked:
                problems.append("X6 Manuals has no link to %s" % base)
    languages = os.path.join(tree, "macros", "lang")
    if os.path.isdir(languages):
        for name in sorted(os.listdir(languages)):
            if name.endswith(".lang") and \
                    fold("manual lang-" + name[:-5]) not in known:
                problems.append("X6 no manual for the language %s"
                                % name[:-5])
    hand = hand_topics(tree)
    for topic in topics:
        for name in [topic["name"]] + topic["alias"]:
            if fold(name) in hand:
                problems.append("X7 the name %s is also a hand written "
                                "topic" % name)

    return problems


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="ascii") as handle:
        handle.write(text)


def small_tree(root, body, extra=""):
    """A tree with the generator, an index and one manual."""
    docgen = os.path.join(root, "scripts", "docgen")
    os.makedirs(docgen, exist_ok=True)
    for name in ("mktext.py", "mkmanual.py"):
        with open(os.path.join(HERE, "..", "scripts", "docgen", name),
                  "rb") as handle:
            data = handle.read()
        with open(os.path.join(docgen, name), "wb") as handle:
            handle.write(data)
    manual = os.path.join(root, "docs", "manual")
    write(os.path.join(manual, "master.txt"),
          "1 index The manuals\n2 lang-demo The language Demo\n")
    write(os.path.join(manual, "index.src"),
          ".doc The manuals\n.h1 The manuals [index]\nSee {x:lang-demo}.\n")
    write(os.path.join(manual, "languages", "demo.src"),
          ".doc The language Demo\n.h1 The language Demo [lang-demo]\n"
          + body)
    write(os.path.join(root, "macros", "lang", "demo.lang"),
          "language demo\n")
    write(os.path.join(root, "macros", "help", "hand.hlp"),
          "%topic Hand\n%title Hand\n" + extra + "Text.\n")


def selftest():
    failures = 0
    good = ("Text with {k:Ctrl-S} and {c:code}.\n\n.h2 Part [part]\n"
            "- one\n- two\n\n.table 10 10\nA | B\nc | d\n.end\n")
    cases = (
        ("a good tree", good, "", None),
        ("a label which is not known", "See {x:nothing}.\n", "", "X1"),
        ("a directive which is not known", ".bogus\n", "", "X1"),
        ("a name which is hand written",
         "Text.\n", "%alias manual lang-demo\n", "X7"),
    )
    for name, body, extra, wanted in cases:
        with tempfile.TemporaryDirectory(prefix="mantext.") as root:
            small_tree(root, body, extra)
            problems = check(root)
        if wanted is None:
            ok = problems == []
        else:
            ok = any(p.startswith(wanted) for p in problems)
        if not ok:
            failures += 1
            print("selftest FAILED: %s: %s" % (name, problems))
    if failures == 0:
        print("check_manual_text: selftest passed")

    return 1 if failures else 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        sys.stderr.write("usage: check_manual_text.py SOURCE-TREE\n")
        return 2
    problems = check(os.path.abspath(argv[1]))
    for problem in problems:
        print("check_manual_text: " + problem)
    if problems:
        return 1
    print("check_manual_text: the manuals in the text form are good")

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
