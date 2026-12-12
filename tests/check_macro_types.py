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

# This program tests the static check of the types of the macros (worklist
# item C212).  Usage:
#
#     python3 -I -B check_macro_types.py SOURCE-TREE LMSBCB
#
# where LMSBCB is the built program lmsbcb.  It checks that:
# 1. lmsbcb --check reports, for the inputs tests/macros/typeerr_*.cb, exactly
#    the lines of tests/macros/typeerr_expected.txt, with the directory of
#    each file left out (the directory differs from one machine to another);
# 2. the number of macros which the check reads in the tree (macros/ and
#    tests/macros/, without the typeerr inputs) equals the number of macro
#    definitions found in those files by a plain scan of the text;
# 3. the tree itself has no finding (scripts/lmsb-check-macros is clean);
# 4. the list of the primitives which give a bool, in src/macro_check.c, is
#    sorted and holds exactly the primitives whose C function only returns a
#    bool.
# The status is 1 when something differs.

import glob
import os
import re
import subprocess
import sys

DEFINITION = re.compile(r"^    (static )?(int|string|bool|list|void) "
                        r"[A-Za-z_][A-Za-z_0-9]*\(")
COUNT = re.compile(r"lmsbcb: checked (\d+) macros, (\d+) findings")


def run(lmsbcb, files):
    result = subprocess.run([lmsbcb, "--check"] + files,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            universal_newlines=True, check=False)
    return result.returncode, result.stdout, result.stderr


def strip_directories(text):
    lines = []
    for line in text.splitlines():
        lines.append(re.sub(r"^\S*/", "", line))
    return lines


def macro_files(source):
    names = glob.glob(os.path.join(source, "macros", "*.cb"))
    names += glob.glob(os.path.join(source, "tests", "macros", "*.cb"))
    return sorted(n for n in names if not os.path.basename(n).startswith(
        "typeerr_"))


def scan_definitions(names):
    count = 0
    for name in names:
        with open(name, "r", encoding="ascii") as f:
            for line in f:
                if DEFINITION.match(line) is not None:
                    count += 1
    return count


def check_typeerr(source, lmsbcb, failures):
    inputs = sorted(glob.glob(os.path.join(source, "tests", "macros",
                                           "typeerr_*.cb")))
    status, out, err = run(lmsbcb, inputs)
    expected_path = os.path.join(source, "tests", "macros",
                                 "typeerr_expected.txt")
    with open(expected_path, "r", encoding="ascii") as f:
        expected = [line.rstrip("\n") for line in f
                    if not line.startswith("#")]
    actual = strip_directories(out)
    if actual != expected:
        failures.append("typeerr: the findings differ from %s:\n%s\n%s"
                        % (expected_path, "\n".join(actual), err))
    if status != 1:
        failures.append("typeerr: the status is %d, not 1" % status)


def check_tree(source, lmsbcb, failures):
    names = macro_files(source)
    status, out, err = run(lmsbcb, names)
    match = COUNT.search(out)
    if match is None:
        failures.append("tree: no count in the output: %s" % out)
        return
    macros = int(match.group(1))
    findings = int(match.group(2))
    scanned = scan_definitions(names)
    if macros != scanned:
        failures.append("tree: the check read %d macros, the scan of the "
                        "text found %d" % (macros, scanned))
    if findings != 0 or status != 0:
        failures.append("tree: %d findings\n%s\n%s" % (findings, out, err))


PRIMITIVE = re.compile(r'\{\s*"([a-z_0-9]+)",\s*"[^"]*",\s*(\w+)\s*\}')
RETURN = re.compile(r"macro_return_(\w+)\(")


def bool_primitives_of_source(source):
    """The primitives which only return a bool, found in src/*.c."""
    found = set()
    for name in glob.glob(os.path.join(source, "src", "*.c")):
        with open(name, "r", encoding="ascii") as f:
            text = f.read()
        for match in PRIMITIVE.finditer(text):
            body = re.search(r"^" + match.group(2) +
                             r"\(.*?\n\{\n(.*?)\n\}\n", text,
                             re.S | re.M)
            if body is None:
                continue
            if set(RETURN.findall(body.group(1))) == {"bool"}:
                found.add(match.group(1))
    return found


def check_bool_list(source, failures):
    """The list of bool primitives of the check is right and sorted."""
    path = os.path.join(source, "src", "macro_check.c")
    with open(path, "r", encoding="ascii") as f:
        text = f.read()
    block = re.search(r"bool_primitives\[\] = \{(.*?)\};", text, re.S)
    if block is None:
        failures.append("bool list: not found in %s" % path)
        return
    listed = re.findall(r'"([a-z_0-9]+)"', block.group(1))
    if listed != sorted(listed):
        failures.append("bool list: the names are not sorted")
    wanted = bool_primitives_of_source(source)
    missing = sorted(wanted - set(listed))
    extra = sorted(set(listed) - wanted)
    if missing:
        failures.append("bool list: primitives which give only a bool and "
                        "are not listed: %s" % " ".join(missing))
    if extra:
        failures.append("bool list: names which are not primitives that "
                        "give only a bool: %s" % " ".join(extra))


def main(argv):
    if len(argv) != 3:
        print("Usage: check_macro_types.py SOURCE-TREE LMSBCB")
        return 2
    source = argv[1]
    lmsbcb = argv[2]
    failures = []

    check_typeerr(source, lmsbcb, failures)
    check_tree(source, lmsbcb, failures)
    check_bool_list(source, failures)
    for failure in failures:
        print(failure)
    if failures:
        return 1
    print("check_macro_types: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
