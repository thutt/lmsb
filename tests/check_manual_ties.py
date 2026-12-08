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

# This program ties the manuals of lmsb to the program (worklist item
# C117p).  Usage:
#
#     python3 -I -B check_manual_ties.py SOURCE-TREE
#     python3 -I -B check_manual_ties.py --selftest
#
# The checks are:
#
#   T1  Every module macros/NAME.cb has the manual docs/manual/macros/NAME.src
#       and every such manual has a module.
#   T2  Every language macros/lang/NAME.lang has the manual
#       docs/manual/languages/NAME.src and every such manual has a language.
#   T3  Every keycap {k:...} of a manual names a key of a key table
#       (macros/keytables/default.keys or common.keys), or a key which the
#       program takes outside the tables (the list ALLOWED below), or a
#       single character (the keys of the dialogs and of the directory
#       editor).  The case of a letter after a modifier does not count.
#   T4  Every manual is a line of docs/manual/master.txt, the lines are
#       numbered 1, 2, 3 and so on, each line names a manual which exists,
#       and the title of the line is the title of the manual (its .doc line).
#   T5  Every manual is named in the index docs/manual/index.src by a
#       reference {x:LABEL}, in the order of master.txt.
#   T6  No manual and no key table mentions the original BRIEF or DOS.  The
#       words in the program font {c:...} and in code blocks are names of the
#       program (the scheme brief) and are not read.  The primitive dos is
#       named at the start of its headline and of its first sentence.
#   T7  The generator makes a document of every manual, so that a source with
#       a directive which the generator does not know is found without the
#       Printer of Strata.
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
KINDS = (("program", "prog-"), ("macros", "mac-"), ("languages", "lang-"))
KEYCAP = re.compile(r"\{k:((?:[^{}]|\{\{|\}\})*)\}")
PROGRAM_FONT = re.compile(r"\{c:(?:[^{}]|\{\{|\}\})*\}")
REFERENCE = re.compile(r"\{x:([A-Za-z0-9_-]+)\}")
PRIMITIVE_DOS = re.compile(r"^(\.h3 )?dos( \(command\)|\s*$)")
LABEL = re.compile(r"^(\.h[1-4] .*)\[[A-Za-z0-9_-]+\]\s*$")
ORIGINAL = re.compile(r"\b(brief|dos)\b", re.IGNORECASE)
MODIFIERS = ("Shift", "Ctrl", "Alt")

# Keys which a manual names and which no key table binds: the keys that the
# program takes in prompts, menus, dialogs and terminal windows, the
# modifiers named alone, keys that an example assigns, the keys that the
# window manager and the X server take, and the placeholder KEY.
ALLOWED = (
    "Esc", "Alt", "Ctrl", "Shift", "Alt-Down", "Ctrl-Break", "Shift-PgUp",
    "Shift-PgDn", "Alt-F5", "Alt-F6", "Alt-F11", "Ctrl-K", "Ctrl-L",
    "Ctrl-Alt-U", "Alt-z", "F12", "KEY")


def read(path):
    """Return the text of a file, which must be ASCII."""
    with open(path, encoding="ascii") as handle:
        return handle.read()


def names_in(directory, suffix):
    """Return the sorted names of the files of a directory without suffix."""
    if not os.path.isdir(directory):
        return []
    return sorted(name[:-len(suffix)] for name in os.listdir(directory)
                  if name.endswith(suffix))


def manuals(tree):
    """Return a list of (document name, label, path) of every manual."""
    found = []
    base = os.path.join(tree, "docs", "manual")
    for kind, prefix in KINDS:
        for name in names_in(os.path.join(base, kind), ".src"):
            found.append((prefix + name, prefix + name.replace("_", "-"),
                          os.path.join(base, kind, name + ".src")))
    index = os.path.join(base, "index.src")
    if os.path.isfile(index):
        found.append(("index", "index", index))
    return found


def title_of(path):
    """Return the title of a manual, the text of its .doc line."""
    for line in read(path).split("\n"):
        if line.startswith(".doc "):
            return line[5:].strip()
    return ""


def canonical(name):
    """Return the name of a key in lower case for the comparison."""
    return name.replace("{{", "{").replace("}}", "}").lower()


def table_keys(tree):
    """Return the keys of the key tables, in lower case."""
    keys = set()
    for table in ("default.keys", "common.keys"):
        path = os.path.join(tree, "macros", "keytables", table)
        if not os.path.isfile(path):
            continue
        for line in read(path).split("\n"):
            if line.startswith("<") and " " in line:
                token = line.split(" ", 1)[0]
                if token.endswith(">"):
                    keys.add(canonical(token[1:-1]))
    return keys


def punctuation(name):
    """Return the form of a key in which a punctuation character after a
    modifier is spelled as the key table does."""
    spelled = {"]": "bracketright", "[": "bracketleft", ".": "period",
               ",": "comma", "/": "slash", "\\": "backslash",
               ";": "semicolon", "'": "apostrophe", "=": "equal",
               "`": "grave", "-": "minus"}
    parts = name.split("-")
    if len(parts) > 1 and parts[-1] == "" and len(parts) > 2:
        parts = parts[:-2] + ["-"]
    rest = parts[-1]
    if len(parts) > 1 and rest in spelled:
        parts[-1] = spelled[rest]
    return "-".join(parts)


def check_modules(tree, bad):
    """Checks T1 and T2."""
    base = os.path.join(tree, "docs", "manual")
    pairs = (("T1", os.path.join(tree, "macros"), ".cb", "macros",
              "the module"),
             ("T2", os.path.join(tree, "macros", "lang"), ".lang",
              "languages", "the language"))
    for rule, source, suffix, kind, what in pairs:
        have = names_in(source, suffix)
        manual = names_in(os.path.join(base, kind), ".src")
        for name in have:
            if name not in manual:
                bad.append("%s %s %s has no manual %s/%s.src" %
                           (rule, what, name, kind, name))
        for name in manual:
            if name not in have:
                bad.append("%s the manual %s/%s.src has no %s" %
                           (rule, kind, name, what.split()[1]))


def check_keys(tree, bad):
    """Check T3."""
    table = table_keys(tree)
    allowed = set(canonical(name) for name in ALLOWED)
    for name, _, path in manuals(tree):
        for number, line in enumerate(read(path).split("\n"), 1):
            for found in KEYCAP.findall(line):
                key = canonical(found)
                if key in table or key in allowed or len(key) == 1:
                    continue
                if punctuation(key) in table:
                    continue
                bad.append("T3 %s:%d the key {k:%s} is in no key table" %
                           (name, number, found))


def read_master(tree, bad):
    """Return the lines of master.txt as (number, name, title)."""
    path = os.path.join(tree, "docs", "manual", "master.txt")
    if not os.path.isfile(path):
        bad.append("T4 docs/manual/master.txt is missing")
        return []
    lines = []
    for number, line in enumerate(read(path).split("\n"), 1):
        if line.strip() == "" or line.startswith("#"):
            continue
        fields = line.split(None, 2)
        if len(fields) != 3 or not fields[0].isdigit():
            bad.append("T4 master.txt:%d is not NUMBER BASENAME TITLE" %
                       number)
            continue
        lines.append((int(fields[0]), fields[1], fields[2].strip()))
    return lines


def check_master(tree, bad):
    """Checks T4 and T5."""
    found = manuals(tree)
    lines = read_master(tree, bad)
    listed = {}
    for position, (number, name, title) in enumerate(lines, 1):
        if number != position:
            bad.append("T4 master.txt: %s has the number %d, not %d" %
                       (name, number, position))
        if name in listed:
            bad.append("T4 master.txt names %s twice" % name)
        listed[name] = title
    for name, _, path in found:
        if name not in listed:
            bad.append("T4 the manual %s is not in master.txt" % name)
        elif listed[name] != title_of(path):
            bad.append("T4 master.txt gives %s the title \"%s\", the manual "
                       "has \"%s\"" % (name, listed[name], title_of(path)))
    names = [name for name, _, _ in found]
    for name in listed:
        if name not in names:
            bad.append("T4 master.txt names %s, which has no manual" % name)
    index = os.path.join(tree, "docs", "manual", "index.src")
    if not os.path.isfile(index):
        bad.append("T5 docs/manual/index.src is missing")
        return
    referred = REFERENCE.findall(read(index))
    labels = dict((name, label) for name, label, _ in found)
    for name, label, _ in found:
        if name != "index" and label not in referred:
            bad.append("T5 the index does not name the manual %s" % name)
    expected = [labels[name] for _, name, _ in lines
                if name in labels and name != "index"]
    actual = [label for label in referred if label in expected]
    if actual != expected and not any(rule.startswith("T5") for rule in bad):
        bad.append("T5 the index lists the manuals in another order than "
                   "master.txt")


def prose(line):
    """Return the text of a line without the program font."""
    return PROGRAM_FONT.sub("", line)


def check_original(tree, bad):
    """Check T6."""
    for name, _, path in manuals(tree):
        code = False
        for number, line in enumerate(read(path).split("\n"), 1):
            if line.startswith(".code"):
                code = True
            if code:
                code = not line.startswith(".end")
                continue
            if line.startswith("#"):
                continue
            text = PRIMITIVE_DOS.sub("", LABEL.sub(r"\1", line))
            found = ORIGINAL.search(prose(text))
            if found is not None:
                bad.append("T6 %s:%d refers to the original: %s" %
                           (name, number, found.group(0)))
    directory = os.path.join(tree, "macros", "keytables")
    if os.path.isdir(directory):
        for name in sorted(os.listdir(directory)):
            for number, line in enumerate(
                    read(os.path.join(directory, name)).split("\n"), 1):
                found = ORIGINAL.search(line)
                if found is not None:
                    bad.append("T6 keytables/%s:%d refers to the original: "
                               "%s" % (name, number, found.group(0)))


def check_generation(tree, bad):
    """Check T7: the generator makes a document of every manual."""
    generator = os.path.join(HERE, "..", "scripts", "docgen", "mkmanual.py")
    with tempfile.TemporaryDirectory(prefix="check_manual_ties.") as work:
        for name, _, path in manuals(tree):
            result = subprocess.run(
                [sys.executable, "-I", "-B", generator, path,
                 os.path.join(work, name + ".doc")],
                capture_output=True, text=True, check=False)
            if result.returncode != 0:
                text = (result.stdout + result.stderr).strip()
                bad.append("T7 %s: the generator fails: %s" %
                           (name, text.split("\n")[-1]))


def problems(tree):
    """Run every check and return the list of problems."""
    bad = []
    check_modules(tree, bad)
    check_keys(tree, bad)
    check_master(tree, bad)
    check_original(tree, bad)
    check_generation(tree, bad)
    return bad


def write(root, relative, text):
    """Write a file of a sample tree."""
    path = os.path.join(root, relative)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="ascii") as handle:
        handle.write(text)


def sample(root):
    """Write a small tree which passes every check."""
    write(root, "macros/m.cb", "// A module.\n")
    write(root, "macros/lang/l.lang", "name l\n")
    write(root, "macros/keytables/default.keys",
          "# A table.\n<Alt-w> write_buffer\n<Ctrl-bracketright> goto\n")
    write(root, "docs/manual/macros/m.src",
          ".doc The m module\n.h1 The m module [mac-m]\n"
          "Press {k:Alt-w} or {k:Ctrl-]} or {k:Esc}.  The scheme {c:brief}.\n")
    write(root, "docs/manual/languages/l.src",
          ".doc The language l\n.h1 The language l [lang-l]\nText.\n")
    write(root, "docs/manual/program/p.src",
          ".doc A program manual\n.h1 A program manual [prog-p]\nText.\n")
    write(root, "docs/manual/index.src",
          ".doc The manuals\n.h1 The manuals [index]\n"
          "{x:prog-p} {x:mac-m} {x:lang-l}\n")
    write(root, "docs/manual/master.txt",
          "# The order.\n1 index The manuals\n2 prog-p A program manual\n"
          "3 mac-m The m module\n4 lang-l The language l\n")


def selftest():
    """Show that a good tree passes and that each check can fail."""
    failed = 0
    with tempfile.TemporaryDirectory(prefix="check_manual_ties.") as root:
        sample(root)
        found = problems(root)
        if found != []:
            print("selftest: the good tree was refused: %r" % found)
            failed += 1
    changes = (
        ("T1", "macros/n.cb", "// Another module.\n"),
        ("T2", "macros/lang/n.lang", "name n\n"),
        ("T2", "docs/manual/languages/z.src",
         ".doc The language z\n.h1 The language z [lang-z]\nText.\n"),
        ("T3", "docs/manual/macros/m.src",
         ".doc The m module\n.h1 The m module [mac-m]\nPress {k:Alt-q}.\n"),
        ("T4", "docs/manual/master.txt",
         "1 index The manuals\n2 prog-p A program manual\n"
         "3 mac-m The m module\n"),
        ("T4", "docs/manual/master.txt",
         "1 index The manuals\n2 prog-p Another title\n"
         "3 mac-m The m module\n4 lang-l The language l\n"),
        ("T4", "docs/manual/master.txt",
         "1 index The manuals\n3 prog-p A program manual\n"
         "4 mac-m The m module\n5 lang-l The language l\n"),
        ("T5", "docs/manual/index.src",
         ".doc The manuals\n.h1 The manuals [index]\n{x:prog-p} {x:mac-m}\n"),
        ("T5", "docs/manual/index.src",
         ".doc The manuals\n.h1 The manuals [index]\n"
         "{x:mac-m} {x:prog-p} {x:lang-l}\n"),
        ("T6", "docs/manual/program/p.src",
         ".doc A program manual\n.h1 A program manual [prog-p]\n"
         "The editor works as the original BRIEF did.\n"),
        ("T6", "docs/manual/program/p.src",
         ".doc A program manual\n.h1 A program manual [prog-p]\n"
         "The colors are those of DOS.\n"),
        ("T6", "macros/keytables/default.keys",
         "# A table of BRIEF.\n<Alt-w> write_buffer\n"
         "<Ctrl-bracketright> goto\n"),
        ("T7", "docs/manual/program/p.src",
         ".doc A program manual\n.h1 A program manual [prog-p]\n"
         ".nosuchdirective\n"),
    )
    for rule, relative, text in changes:
        with tempfile.TemporaryDirectory(prefix="check_manual_ties.") as root:
            sample(root)
            write(root, relative, text)
            found = problems(root)
            if not any(line.startswith(rule + " ") for line in found):
                print("selftest: %s did not fail for a change of %s" %
                      (rule, relative))
                failed += 1
    if failed != 0:
        return 1
    print("check_manual_ties selftest: every check fails on its sample")
    return 0


def main(argv):
    """Run the checks of a tree, or the selftest."""
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        print("usage: check_manual_ties.py SOURCE-TREE | --selftest")
        return 2
    found = problems(os.path.abspath(argv[1]))
    for line in found:
        print("check_manual_ties: " + line)
    if found:
        print("check_manual_ties: %d problem(s)" % len(found))
        return 1
    print("check_manual_ties: the manuals are tied to the program")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
