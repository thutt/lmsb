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

# This program checks the manuals of the program (worklist item C117c).  Every
# key of the default key table, macros/keytables/default.keys, must be named
# in a keycap, {k:...}, in a source of docs/manual/program.  Usage:
#
#     python3 -I -B check_keys_manual.py SOURCE-TREE
#     python3 -I -B check_keys_manual.py --selftest
#
# The key list of lmsb (Shift-F1) writes a punctuation key with a modifier as
# its character, so the keycap {k:Ctrl-]} names the key <Ctrl-bracketright>
# of the table.  The test accepts both forms.  The option --selftest shows that
# the test can fail: it makes a small tree in which a manual lacks one key and
# checks that the test reports exactly that key, and that a complete tree
# passes.  The status is 1 when a key is missing.

import os
import re
import shutil
import sys
import tempfile

KEYCAP = re.compile(r"\{k:((?:[^{}]|\{\{|\}\})*)\}")
MODIFIERS = ("Shift", "Ctrl", "Alt")
CHARACTERS = {
    "]": "bracketright", "[": "bracketleft", ".": "period", ",": "comma",
    "/": "slash", "\\": "backslash", ";": "semicolon", "'": "apostrophe",
    "=": "equal", "`": "grave",
}


def canonical(name):
    """Return the name of a key in the form of the key table."""
    parts = []
    rest = name
    while True:
        found = False
        for modifier in MODIFIERS:
            prefix = modifier + "-"
            if rest.startswith(prefix) and len(rest) > len(prefix):
                parts.append(modifier)
                rest = rest[len(prefix):]
                found = True
                break
        if not found:
            break
    if parts and rest in CHARACTERS:
        rest = CHARACTERS[rest]
    return "-".join(parts + [rest])


def table_keys(path):
    """Return the keys of a key table file in their canonical form."""
    keys = []
    with open(path, encoding="ascii") as handle:
        for line in handle:
            if line.startswith("<") and " " in line:
                token = line.split(" ", 1)[0]
                if token.endswith(">"):
                    keys.append(canonical(token[1:-1]))
    return keys


def named_keys(directory):
    """Return the canonical keys named in keycaps of the sources."""
    names = set()
    for name in sorted(os.listdir(directory)):
        if name.endswith(".src"):
            path = os.path.join(directory, name)
            with open(path, encoding="ascii") as handle:
                text = handle.read()
            for found in KEYCAP.findall(text):
                text_of_key = found.replace("{{", "{").replace("}}", "}")
                names.add(canonical(text_of_key))
    return names


def missing_keys(tree):
    """Return the keys of the default table that no manual names."""
    table = os.path.join(tree, "macros", "keytables", "default.keys")
    directory = os.path.join(tree, "docs", "manual", "program")
    if not os.path.isfile(table):
        raise SystemExit("check_keys_manual: %s is missing" % table)
    if not os.path.isdir(directory):
        raise SystemExit("check_keys_manual: %s is missing" % directory)
    named = named_keys(directory)
    return [key for key in table_keys(table) if key not in named]


def check(tree):
    """Report the missing keys of a tree and return the status."""
    missing = missing_keys(tree)
    for key in missing:
        print("check_keys_manual: the key <%s> is in no manual" % key)
    if missing:
        print("check_keys_manual: %d key(s) are not named" % len(missing))
        return 1
    print("check_keys_manual: every key of the default table is named")
    return 0


def selftest():
    """Show that the test fails for a missing key and passes otherwise."""
    root = tempfile.mkdtemp(prefix="check_keys_manual.")
    try:
        os.makedirs(os.path.join(root, "macros", "keytables"))
        os.makedirs(os.path.join(root, "docs", "manual", "program"))
        with open(os.path.join(root, "macros", "keytables", "default.keys"),
                  "w", encoding="ascii") as handle:
            handle.write("# A sample table.\n<Alt-w> write_buffer\n"
                         "<Ctrl-bracketright> brace::goto_match\n"
                         "<}> indent::electric }\n"
                         "<Shift-Alt-w> session_files::write_key\n")
        source = os.path.join(root, "docs", "manual", "program", "x.src")
        with open(source, "w", encoding="ascii") as handle:
            handle.write("{k:Alt-w} {k:Ctrl-]} {k:}}}\n")
        failures = []
        found = missing_keys(root)
        if found != ["Shift-Alt-w"]:
            failures.append("a missing key was not found exactly: %r" % found)
        with open(source, "w", encoding="ascii") as handle:
            handle.write("{k:Alt-w} {k:Ctrl-]} {k:}}} {k:Shift-Alt-w}\n")
        found = missing_keys(root)
        if found:
            failures.append("a complete manual was refused: %r" % found)
        if canonical("Alt-,") != "Alt-comma":
            failures.append("the punctuation form was not understood")
        for failure in failures:
            print("check_keys_manual: selftest FAILED: " + failure)
        if failures:
            return 1
        print("check_keys_manual: selftest passed: the test fails for a "
              "missing key and passes for a complete manual")
        return 0
    finally:
        shutil.rmtree(root)


def main(argv):
    """Run the check or the selftest."""
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        print("usage: check_keys_manual.py SOURCE-TREE | --selftest")
        return 2
    return check(argv[1])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
