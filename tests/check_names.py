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

# This program checks that the old raw name of the program (a bare letter b)
# does not come back (item B24).  The program, the scripts, the module, the
# environment variables and the files are called lmsb.  Usage:
#
#     python3 -I -B check_names.py EDITOR-DIRECTORY
#
# It scans src, scripts, macros, tests and docs, and the files at the top of
# the directory, for the patterns of the old name (the scripts b-build and
# b-env, the module b::, the variables B_X, the messages "b: ...", the usage
# text, the paths of the configuration and of the sockets, and the like) and
# prints each line which has one.  In the text of the documents, of the
# scripts, in the comments and in the strings of src it also looks for the letter b as a word
# which stands for the program; the lines which have a variable, a template, a
# list item or a file name b are listed in ALLOW with the reason.  The files
# of the probes of the original (DOS), the results and the license text are
# not checked, nor are docs/DECISIONS.txt and worklist.txt (they tell what
# was renamed).  The program exits with a status which is not zero if there is
# a line at fault.

import os
import re
import sys

SKIP_DIRS = {"results", "screenshots", ".git", ".b", "probe", "keys",
             "terminals", "fonts", "language", "original", "docgen"}
# The record of the decisions and the worklist describe the old names (the
# rename itself is item B24), so they are not checked.
SKIP_FILES = {"COPYING", "check_names.py", "DECISIONS.txt", "worklist.txt"}

# Patterns which are the old name wherever they stand.  Written with a group
# so that this file does not match itself.
TOKENS = [
    (re.compile(r"(?<![\w./-])b[-](build|env|show-config|set-build-type|"
                r"net-)"), "script or temporary name"),
    (re.compile(r"(?<![\w:.-])b::"), "module name"),
    (re.compile(r"(?:^|[^A-Za-z0-9_])(?:-D)?B_[A-Z]"), "variable B_X"),
    (re.compile(r"(?<![\w.-])b\.cb\b"), "start-up file"),
    (re.compile(r"\bmodule b\b"), "module declaration"),
    (re.compile(r"\bb_(debug|release|asan|pid)\b"), "C or shell name"),
    (re.compile(r"[\"'`]b: |^b: "), "message prefix"),
    (re.compile(r"Usage: b\b"), "usage text"),
    (re.compile(r"(?<![\w.-])b --help"), "usage hint"),
    (re.compile(r"\bb is (free software|distributed in the hope)"),
     "license notice"),
    (re.compile(r"with b\.\s+If not"), "license notice"),
    (re.compile(r"(?:_HOME|\.config|state|share|xdg)/b(?:/|\b)(?!-)"),
     "directory"),
    (re.compile(r"/b/(config|recovery|macros)\b"), "directory"),
    (re.compile(r"/b-(PID|UID|%ld)"), "socket name"),
    (re.compile(r"(?:/debug|/release|/asan|\$\(O\)|\}|lone)/b\b(?!\.)"),
     "build product"),
    (re.compile(r"\bb\.err\b"), "error file"),
    (re.compile(r"\.b-save\."), "temporary name"),
    (re.compile(r"\" b - "), "window title"),
    (re.compile(r"\bbcb\b"), "macro compiler"),
]

# Lines which have a token above and are right: the test of the macro engine
# uses a module b of its own (the second of two modules).
TOKEN_ALLOW = {
    "tests/test_macro.c": ["b::", "b.cb"],
    "tests/test_editor.c": ["/nowhere/a:/nowhere/b:::"],
}

# The letter b as a word which stands for the program, in prose.
PROSE = re.compile(r"(?<![\w.%/\-'\"$\\(])b(?![\w\-\"/%$]|'(?!s\b)|\.\w)")

# Lines of prose with a b which is not the program: variables of examples,
# names of templates, keys, items of a list and the like.
ALLOW = {
    "docs/MACRO-DESIGN.txt": ["int a, b = 1"],
    "docs/MACRO-PRIMITIVES.txt": ["above (a, b)", "b; above_eq (a, b)"],
    "docs/SEARCH-DESIGN.txt": ["a|b@c"],
    "docs/LANGUAGE-DATA.txt": ["Pascal accepts b and B"],
    "docs/MACRO-REFERENCE.txt": ["int a, b", "name (a, b)", "list b", "b +=",
                                 "b * 100", "b != 0", "a + b", "int b",
                                 "return b;", "a == b", "(a, b)", "a, b, c",
                                 "a = b = c", "int, int b", "\"a,b,,c\"",
                                 "\"a\", \"b\"", "insert(\"b\")", "number(b)",
                                 "sprintf_int(b)", "above (int a, int b)",
                                 "window b", "row of b", "{b+}", "buffer-is",
                                 "run ex_words", "b is 7", "put_parm(0, b)",
                                 "\"%d,%d\", a, b"],
    "src/macro_parse.c": ["int a, b = 1"],
    "src/macro_parse.h": ["a and b", "a, b", "and b.", "uses b"],
    "src/macro_windows.c": ["(a, b)", "window b", "row of b"],
}

C_COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
C_STRING = re.compile(r'"(?:[^"\\\n]|\\.)*"')
TEXT_EXT = {".txt", ".sh", ".py", ".list", ""}


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def prose_lines(path, text):
    # Give (line number, line) pairs of the places where prose may name the
    # program: the whole document, or the comments of a source file.
    ext = os.path.splitext(path)[1]
    lines = text.split("\n")
    if path.startswith("src/") and ext in (".c", ".h"):
        found = {}
        for m in C_COMMENT.finditer(text):
            first = line_of(text, m.start())
            for k, part in enumerate(m.group(0).split("\n")):
                found[first + k] = part
        for n, line in enumerate(lines, 1):
            for m in C_STRING.finditer(line):
                found[n] = found.get(n, "") + " " + m.group(0)
        return sorted(found.items())
    if path.startswith("scripts/"):
        return [(n, l) for n, l in enumerate(lines, 1)
                if l.lstrip().startswith("#")]
    if ext in TEXT_EXT and not path.startswith("tests/"):
        return list(enumerate(lines, 1))
    return []


def main():
    root = sys.argv[1]
    bad = []
    for base, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for name in files:
            if name in SKIP_FILES:
                continue
            full = os.path.join(base, name)
            path = os.path.relpath(full, root)
            if path.startswith("macros/lang/"):
                continue
            try:
                text = open(full, encoding="utf-8").read()
            except (UnicodeDecodeError, OSError):
                continue
            top = path.split(os.sep)[0]
            if os.sep in path and top not in ("src", "scripts", "macros",
                                              "tests", "docs"):
                continue
            allow = TOKEN_ALLOW.get(path, [])
            for n, line in enumerate(text.split("\n"), 1):
                for rx, what in TOKENS:
                    if rx.search(line) and \
                            not any(a in line for a in allow):
                        bad.append((path, n, what, line.strip()))
            allowed = ALLOW.get(path, [])
            for n, line in prose_lines(path, text):
                if PROSE.search(line) and \
                        not any(a in line for a in allowed):
                    bad.append((path, n, "the program as b", line.strip()))
    for path, n, what, line in sorted(set(bad)):
        print("%s:%d: %s: %s" % (path, n, what, line[:100]))
    if bad:
        print("check_names: %d lines at fault" % len(set(bad)))
        sys.exit(1)
    print("check_names: the old name b has not come back")


main()
