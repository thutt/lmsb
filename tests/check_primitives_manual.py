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

# This program checks the manuals of the primitives (worklist item C117d).
# Usage:
#
#     python3 -I -B check_primitives_manual.py SOURCE-TREE
#     python3 -I -B check_primitives_manual.py --selftest
#
# The primitives of the program are the entries of the tables of struct
# macro_primitive in src/*.c: every table that a call of
# macro_register_primitives gives to the engine.  The manuals of the
# primitives are the sources docs/manual/program/primitives-*.src.  The
# program fails (status 1) unless
#
#   P1  every primitive is the headline of exactly one entry (a headline of
#       the third level) in the manuals of the primitives;
#   P2  no entry names a primitive that does not exist;
#   P3  the entries of one manual are in alphabetic order;
#   P4  every entry has the parts that the manual promises: the call, the
#       lines "Arguments:", "Result:", "Messages:" and "Related:";
#   P5  the primitive that the line "Related:" names exists, and it is not
#       the entry itself;
#   P6  every table of primitives is read: a call of the registration names
#       a table that this program found.
#
# The selftest makes a small tree for each rule and shows that the rule
# fails on it.

import os
import re
import sys
import tempfile

TABLE = re.compile(
    r"static\s+const\s+struct\s+macro_primitive\s+(\w+)\s*\[\s*\]\s*=\s*\{"
    r"(.*?)\n\};", re.S)
ROW = re.compile(
    r'\{\s*"([a-z_][a-z_0-9]*)"\s*,\s*"([A-Za-z*]*)"\s*,\s*[A-Za-z_0-9]+\s*\}')
REGISTER = re.compile(r"macro_register_primitives\s*\(\s*[^,]+,\s*(\w+)\s*,")
HEADLINE = re.compile(r"^\.h3\s+(\S+)\s+\[([A-Za-z0-9_-]+)\]\s*$")
RELATED = re.compile(r"^Related:\s*\{c:([a-z_][a-z_0-9]*)\}")
PARTS = ("Arguments:", "Result:", "Messages:", "Related:")


def read(path):
    """Return the text of a file."""
    with open(path, encoding="utf-8") as handle:
        return handle.read()


def program_primitives(tree, problems):
    """Return the list of the primitives that the source tables name."""
    names = []
    tables = set()
    registered = set()
    source = os.path.join(tree, "src")
    for name in sorted(os.listdir(source)):
        if not name.endswith(".c"):
            continue
        text = read(os.path.join(source, name))
        for table, body in TABLE.findall(text):
            tables.add(table)
            names.extend(row[0] for row in ROW.findall(body))
        if name != "macro_vm.c":
            registered.update(REGISTER.findall(text))
    for table in sorted(registered - tables):
        problems.append("P6 src: the table %s is registered but not read"
                        % table)
    return names


def manual_entries(tree, problems):
    """Return {file: [(name, label, [lines of the entry])]}."""
    found = {}
    directory = os.path.join(tree, "docs", "manual", "program")
    if not os.path.isdir(directory):
        problems.append("P1 %s does not exist" % directory)
        return found
    for name in sorted(os.listdir(directory)):
        if not (name.startswith("primitives-") and name.endswith(".src")):
            continue
        entries = []
        for line in read(os.path.join(directory, name)).split("\n"):
            match = HEADLINE.match(line)
            if match is not None:
                entries.append((match.group(1), match.group(2), []))
            elif line.startswith(".h") and entries:
                entries.append(("", "", []))
            elif entries:
                entries[-1][2].append(line)
        found[name] = [entry for entry in entries if entry[0] != ""]
    return found


def check(tree):
    """Return the list of problems of the manuals of a source tree."""
    problems = []
    primitives = program_primitives(tree, problems)
    known = set(primitives)
    for name in sorted(known):
        if primitives.count(name) != 1:
            problems.append("P1 src: the primitive %s is in two tables"
                            % name)
    manuals = manual_entries(tree, problems)
    seen = {}
    for manual, entries in sorted(manuals.items()):
        names = [entry[0] for entry in entries]
        if names != sorted(names):
            problems.append("P3 %s: the entries are not in alphabetic order"
                            % manual)
        for name, label, lines in entries:
            seen.setdefault(name, []).append(manual)
            if name not in known:
                problems.append("P2 %s: the entry %s is no primitive"
                                % (manual, name))
            body = "\n".join(lines)
            for part in PARTS:
                if part not in body:
                    problems.append("P4 %s: the entry %s has no line %s"
                                    % (manual, name, part))
            for line in lines:
                match = RELATED.match(line)
                if match is not None:
                    related = match.group(1)
                    if related not in known or related == name:
                        problems.append(
                            "P5 %s: the entry %s is related to %s"
                            % (manual, name, related))
    for name in sorted(known):
        count = len(seen.get(name, []))
        if count == 0:
            problems.append("P1 the primitive %s has no entry" % name)
        elif count > 1:
            problems.append("P1 the primitive %s has %d entries (%s)"
                            % (name, count, ", ".join(seen[name])))
    return problems


ENTRY = """.h3 %s [prog-primitives-x-%s]
Does %s.
.code
%s ()
.end
Arguments: none.
Result: none.
Messages: none.
Related: {c:%s}, {x:prog-primitives-x-%s}.
"""


def sample_tree(root, primitives, entries):
    """Make a small tree with the given primitives and manual entries."""
    os.makedirs(os.path.join(root, "src"))
    os.makedirs(os.path.join(root, "docs", "manual", "program"))
    rows = "".join('    { "%s", "", prim_%s },\n' % (n, n) for n in primitives)
    with open(os.path.join(root, "src", "macro_x.c"), "w") as handle:
        handle.write("static const struct macro_primitive primitives[] = {\n"
                     + rows + "};\n\nint\nf(void)\n{\n    return "
                     "macro_register_primitives(e, primitives, 1);\n}\n")
    text = (".h1 Primitives [prog-primitives-x]\n"
            ".h2 List [prog-primitives-x-l]\n")
    for text_entry in entries:
        text += text_entry
    path = os.path.join(root, "docs", "manual", "program", "primitives-x.src")
    with open(path, "w") as handle:
        handle.write(text)


def entry(name, related="beta", part=None):
    """Return the source of an entry, without the part named."""
    text = ENTRY % (name, name, name, name, related, related)
    if part is not None:
        text = "\n".join(line for line in text.split("\n")
                         if not line.startswith(part))
    return text


def selftest():
    """Show that each rule can fail: a tree made for it is reported."""
    cases = {
        "P1": (["alpha", "beta"], [entry("alpha")]),
        "P2": (["alpha"], [entry("alpha"), entry("beta", "alpha")]),
        "P3": (["alpha", "beta"], [entry("beta", "alpha"), entry("alpha")]),
        "P4": (["alpha", "beta"], [entry("alpha", part="Messages:"),
                                   entry("beta", "alpha")]),
        "P5": (["alpha", "beta"], [entry("alpha", "alpha"),
                                   entry("beta", "alpha")]),
    }
    failed = 0
    with tempfile.TemporaryDirectory() as base:
        good = os.path.join(base, "good")
        sample_tree(good, ["alpha", "beta"],
                    [entry("alpha"), entry("beta", "alpha")])
        if check(good):
            print("selftest: a good tree is reported: %s" % check(good))
            failed += 1
        for rule, (primitives, entries) in sorted(cases.items()):
            root = os.path.join(base, rule)
            sample_tree(root, primitives, entries)
            if not any(line.startswith(rule + " ") for line in check(root)):
                print("selftest: rule %s did not fail" % rule)
                failed += 1
        # A primitive that is in no entry and an entry in two manuals.
        root = os.path.join(base, "P1b")
        sample_tree(root, ["alpha", "beta"], [entry("alpha"),
                                              entry("beta", "alpha")])
        with open(os.path.join(root, "docs", "manual", "program",
                               "primitives-y.src"), "w") as handle:
            handle.write(".h1 More [prog-primitives-y]\n" + entry("alpha",
                         "beta"))
        if not any("has 2 entries" in line for line in check(root)):
            print("selftest: rule P1 (two entries) did not fail")
            failed += 1
        # A table that the registration names and that is not read.
        root = os.path.join(base, "P6")
        sample_tree(root, ["alpha"], [entry("alpha", "alpha")])
        with open(os.path.join(root, "src", "macro_y.c"), "w") as handle:
            handle.write("int\ng(void)\n{\n    return "
                         "macro_register_primitives(e, other, 1);\n}\n")
        if not any(line.startswith("P6 ") for line in check(root)):
            print("selftest: rule P6 did not fail")
            failed += 1
    if failed != 0:
        return 1
    print("check_primitives_manual selftest: every rule fails on its sample")
    return 0


def main(argv):
    """Check the manuals of a source tree, or run the selftest."""
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        print("usage: check_primitives_manual.py SOURCE-TREE | --selftest")
        return 2
    problems = check(argv[1])
    for line in problems:
        print(line)
    if problems:
        print("check_primitives_manual: %d problem(s)" % len(problems))
        return 1
    count = len(program_primitives(argv[1], []))
    print("check_primitives_manual: all %d primitives have one entry" % count)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
