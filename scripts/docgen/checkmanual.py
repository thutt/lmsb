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

# This program checks the sources of the manuals of lmsb (docs/manual, the
# style guide docs/MANUAL-STYLE.txt, worklist item C117).  Usage:
#
#     python3 -I -B checkmanual.py [--strict] SOURCE-TREE [FILE.src ...]
#     python3 -I -B checkmanual.py --selftest
#
# Without files every source of docs/manual/program, macros and languages
# is checked.  The rules of this program are:
#
#   L1  The text is ASCII, has no tab and no blank at the end of a line.
#   L2  A line has at most 80 columns.
#   L3  The first headline is a headline of the first level with a label:
#       mac-NAME for macros/NAME.src, lang-NAME for languages/NAME.src and
#       prog-NAME for program/NAME.src, with a hyphen for each underscore of
#       NAME (the generator allows only a-z, 0-9 and the hyphen in a label:
#       the module lang_keys has the label mac-lang-keys).  Every other
#       label begins with it.
#       A label is used once in all the manuals.
#   L4  The headlines of the second level of a macro manual are, in this
#       order, a part of Commands, Settings, Messages, Example, Related.
#       Those of a language manual are all of: How the language is chosen,
#       Tab stops and indent, Comments strings and brackets, Words and
#       colors, Templates, The routine list, Keys, Settings, Related.
#   L5  A reference ({x:label}, {n:label}, {ref:label}) names a label which
#       a headline has, or the label mac-NAME of a module macros/NAME.cb or
#       lang-NAME of a language macros/lang/NAME.lang whose manual is not
#       written yet.  With --strict (the check of unit p) the label must
#       exist.
#   L6  The words of a manual that the style guide forbids: a reference to
#       the original BRIEF, and the words of the code (a C source name, a
#       path of the source tree, a hexadecimal number, struct, malloc).
#   L7  The program font {c:...} is balanced and the braces are written
#       as the generator wants them.
#
# The editorial rules E1 to E31 and the rules of the program font S1 to S4
# are those of Strata (checkeditorial.py and checkstyle.py in this
# directory, copies of the Strata tools, see STRATA-COPY.txt); they are run
# on the same files and their hits are reported too.  The status is 1 when
# anything is reported.

import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
KINDS = (("program", "prog-"), ("macros", "mac-"), ("languages", "lang-"))
MACRO_SECTIONS = ("Commands", "Settings", "Messages", "Example", "Related")
LANGUAGE_SECTIONS = (
    "How the language is chosen", "Tab stops and indent",
    "Comments, strings and brackets", "Words and colors", "Templates",
    "The routine list", "Keys", "Settings", "Related")
HEADLINE = re.compile(r"^\.(h[1-4])\s+(.*?)(?:\s+\[([A-Za-z0-9_-]+)\])?\s*$")
REFERENCE = re.compile(r"\{(?:x|n|ref|X):([A-Za-z0-9_-]+)\}")
FORBIDDEN = re.compile(
    r"\b(brief|originals?|ms-?dos|dosbox|struct|malloc)\b", re.IGNORECASE)
CODE_WORDS = re.compile(
    r"(\bsrc/|\btests/|\bscripts/|\b[A-Za-z0-9_]+\.(c|h)\b|\b0x[0-9A-Fa-f]+\b)")
PROGRAM_FONT = re.compile(r"\{c:(?:[^{}]|\{\{|\}\})*\}")


def source_files(tree):
    """Return every manual source of the tree, kind by kind."""
    found = []
    for kind, _ in KINDS:
        directory = os.path.join(tree, "docs", "manual", kind)
        if not os.path.isdir(directory):
            continue
        for name in sorted(os.listdir(directory)):
            if name.endswith(".src"):
                found.append(os.path.join(directory, name))
    index = os.path.join(tree, "docs", "manual", "index.src")
    if os.path.isfile(index):
        found.append(index)
    return found


def kind_of(path):
    """Return the kind of a source and its label prefix."""
    parent = os.path.basename(os.path.dirname(path))
    for kind, prefix in KINDS:
        if parent == kind:
            return kind, prefix
    return "", ""


def read_lines(path):
    """Return the lines of a source as text, or the error."""
    with open(path, "rb") as handle:
        data = handle.read()
    try:
        return data.decode("ascii").split("\n"), ""
    except UnicodeDecodeError as err:
        return data.decode("latin-1").split("\n"), str(err)


def plain(line):
    """The text of a line without the program font, for the word rules."""
    return PROGRAM_FONT.sub("", line)


def check_text(path, lines, bad):
    """Rules L1, L2, L6 and L7 of one source."""
    code = False
    for number, line in enumerate(lines, 1):
        if line.startswith(".code"):
            code = True
        if line.rstrip("\r") != line or "\t" in line or line != line.rstrip():
            bad.append((path, number, "L1", "tab or blank at the end"))
        if len(line) > 80:
            bad.append((path, number, "L2", "line of %d columns" % len(line)))
        if code or line.startswith("#"):
            if line.startswith(".end"):
                code = False
            continue
        body = plain(line)
        if FORBIDDEN.search(body) is not None:
            bad.append((path, number, "L6", "forbidden word: %s" %
                        FORBIDDEN.search(body).group(0)))
        if CODE_WORDS.search(body) is not None:
            bad.append((path, number, "L6", "word of the code: %s" %
                        CODE_WORDS.search(body).group(0)))
        if line.count("{c:") != len(PROGRAM_FONT.findall(line)):
            bad.append((path, number, "L7", "unbalanced {c:...}"))


def check_headlines(path, lines, labels, bad):
    """Rules L3 and L4 of one source; the labels are added to the table."""
    kind, prefix = kind_of(path)
    name = os.path.basename(path)[:-4].replace("_", "-")
    first = ""
    seconds = []
    for number, line in enumerate(lines, 1):
        found = HEADLINE.match(line)
        if found is None:
            continue
        level, text, label = found.groups()
        if label is None:
            if level != "h4":
                bad.append((path, number, "L3", "a headline has no label"))
            continue
        if label in labels:
            bad.append((path, number, "L3", "label %s used twice" % label))
        labels[label] = (path, number)
        if first == "":
            first = label
            if level != "h1" or label != prefix + name:
                bad.append((path, number, "L3",
                            "the first headline is h1 [%s%s]" %
                            (prefix, name)))
        elif not label.startswith(first):
            bad.append((path, number, "L3",
                        "label %s does not begin with %s" % (label, first)))
        if level == "h2":
            seconds.append((number, text))
    if kind == "macros":
        order = list(MACRO_SECTIONS)
        required = False
    elif kind == "languages":
        order = list(LANGUAGE_SECTIONS)
        required = True
    else:
        return
    position = -1
    names = [text for _, text in seconds]
    for number, text in seconds:
        if text not in order:
            bad.append((path, number, "L4", "unknown section: %s" % text))
        elif order.index(text) <= position:
            bad.append((path, number, "L4", "section out of order: %s" %
                        text))
        else:
            position = order.index(text)
    if required:
        for text in order:
            if text not in names:
                bad.append((path, 1, "L4", "missing section: %s" % text))


def planned(tree, label):
    """True when the label is the first label of a manual which is not
    written yet but will be: a module or a language which exists."""
    for name in (label[4:], label[4:].replace("-", "_")):
        if label.startswith("mac-") and os.path.exists(
                os.path.join(tree, "macros", name + ".cb")):
            return True
    for name in (label[5:], label[5:].replace("-", "_")):
        if label.startswith("lang-") and os.path.exists(
                os.path.join(tree, "macros", "lang", name + ".lang")):
            return True
    return False


def check_references(tree, strict, path, lines, labels, bad):
    """Rule L5 of one source."""
    for number, line in enumerate(lines, 1):
        for found in REFERENCE.finditer(line):
            label = found.group(1)
            if label not in labels and (strict or not planned(tree, label)):
                bad.append((path, number, "L5",
                            "no headline has the label %s" %
                            found.group(1)))


def run_strata_checks(files):
    """Run the copies of the checks of Strata and return their lines."""
    lines = []
    for program in ("checkeditorial.py", "checkstyle.py"):
        result = subprocess.run(
            [sys.executable, "-I", "-B", os.path.join(HERE, program)] + files,
            capture_output=True, text=True, check=False)
        if result.returncode != 0:
            lines.append("== %s" % program)
            lines += (result.stdout + result.stderr).rstrip().split("\n")
    return lines


def check_all(tree, files, strict=False):
    """Check the files (all the sources of the tree when none is given)."""
    everything = source_files(tree)
    files = files or everything
    bad = []
    labels = {}
    texts = {}
    for path in everything:
        lines, error = read_lines(path)
        texts[path] = lines
        if error != "" and path in files:
            bad.append((path, 1, "L1", "not ASCII: " + error))
        check_headlines(path, lines, labels, bad)
    for path in files:
        if path not in texts:
            lines, error = read_lines(path)
            texts[path] = lines
            check_headlines(path, lines, labels, bad)
        check_text(path, texts[path], bad)
        check_references(tree, strict, path, texts[path], labels, bad)
    report = ["%s:%d: %s %s" % (os.path.relpath(p, tree), n, r, t)
              for p, n, r, t in bad if p in files]
    if files:
        report += run_strata_checks(files)
    return report


def selftest():
    """Show that each rule can fail: a source made for it is reported."""
    samples = {
        "L1": ("macros", "x.src", ".h1 The x module [mac-x]\nA\tb.\n"),
        "L2": ("macros", "x.src", ".h1 The x module [mac-x]\n" + "a " * 45
               + "\n"),
        "L3": ("macros", "x.src", ".h1 The x module [mac-y]\nText.\n"),
        "L4": ("macros", "x.src", ".h1 The x module [mac-x]\n"
               ".h2 Related [mac-x-r]\nText.\n.h2 Commands [mac-x-c]\n"
               "Text.\n"),
        "L5": ("macros", "x.src", ".h1 The x module [mac-x]\n"
               "The text is in {x:mac-none}.\n"),
        "L6": ("macros", "x.src", ".h1 The x module [mac-x]\n"
               "The original program does this.\n"),
        "L7": ("macros", "x.src", ".h1 The x module [mac-x]\n"
               "The command {c:run is open.\n"),
    }
    failed = 0
    for rule, (kind, name, text) in sorted(samples.items()):
        with tempfile.TemporaryDirectory() as tree:
            directory = os.path.join(tree, "docs", "manual", kind)
            os.makedirs(directory)
            path = os.path.join(directory, name)
            with open(path, "w", encoding="ascii") as handle:
                handle.write(text)
            report = check_all(tree, [path])
            if not any(" %s " % rule in line for line in report):
                print("selftest: rule %s did not fail" % rule)
                failed += 1
    if failed != 0:
        return 1
    print("checkmanual selftest: every rule fails on its sample")
    return 0


def main(argv):
    """Check the sources named, or all of them."""
    if len(argv) > 1 and argv[1] == "--selftest":
        return selftest()
    if len(argv) < 2:
        print("usage: checkmanual.py SOURCE-TREE [FILE.src ...]")
        return 2
    arguments = [name for name in argv[1:] if name != "--strict"]
    strict = len(arguments) != len(argv) - 1
    tree = os.path.abspath(arguments[0])
    files = [os.path.abspath(name) for name in arguments[1:]]
    report = check_all(tree, files, strict)
    for line in report:
        print(line)
    if report:
        print("checkmanual: %d problem(s)" % len(report))
        return 1
    print("checkmanual: all manuals pass")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
