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

# This program counts the casts in src and tests (item B22) and fails when
# there are more than LIMIT.  A cast is a smell: the types are fixed, or one
# of the conversion functions of src/conv.h is used, which check the value.
# The casts which are left are listed with the reason in docs/CAST-NOTES.txt.
# The number can only go down: when a change removes a cast, lower LIMIT to
# the new count, which the program prints.  Usage:
#
#     python3 -I -B check_casts.py EDITOR-DIRECTORY [list]
#
# With the word list it prints each cast with its file and line.  A cast is
# found in the text of the C files after the comments, the strings and the
# characters have been blanked: a type name in parentheses (a keyword type,
# struct, enum or union with a tag, a name which a typedef gives, or a name
# which ends in _t) followed by the start of an operand.  The operand of
# sizeof is not a cast, and neither is a compound literal.

import os
import re
import sys

LIMIT = 19

KEYWORDS = (r"(?:(?:unsigned|signed|long|short|int|char|double|float|void|"
            r"_Bool)(?:\s+(?:unsigned|signed|long|short|int|char|double))*)")
KNOWN = (r"(?:size_t|ssize_t|ptrdiff_t|intptr_t|uintptr_t|intmax_t|"
         r"uintmax_t|off_t|pid_t|time_t|mode_t|wchar_t|FILE|DIR|va_list|"
         r"[A-Za-z_]\w*_t|Display|Window|XEvent|XftFont|XftColor|XftDraw|"
         r"XRenderColor|KeySym|FcChar8|FcChar32|Atom|Pixmap|Colormap|"
         r"Visual|Cursor|GC|XID|Time|Bool|regex_t|regmatch_t)")


def read(path):
    with open(path) as handle:
        return handle.read()


def source_files(root):
    found = []
    for directory in ("src", "tests"):
        for name in sorted(os.listdir(os.path.join(root, directory))):
            if name.endswith((".c", ".h")):
                found.append(os.path.join(directory, name))
    return found


def typedef_names(root, files):
    names = set()
    for path in files:
        text = read(os.path.join(root, path))
        for m in re.finditer(r"typedef[^;{]*?\b(\w+)\s*;", text):
            names.add(m.group(1))
        for m in re.finditer(
                r"typedef\s+(?:struct|enum|union)\s*\w*\s*\{[^}]*\}\s*"
                r"(\w+)\s*;", text):
            names.add(m.group(1))
        for m in re.finditer(r"typedef\s+[^;(]*\(\s*\*\s*(\w+)\s*\)", text):
            names.add(m.group(1))
    return names


def blank(text):
    # Replace comments, strings and characters by spaces of the same length,
    # so that the places in the result are the places in the text.
    out = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.index("*/", i) + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            j = i + 1
            while text[j] != c:
                if text[j] == "\\":
                    j += 1
                j += 1
            out.append(c + " " * (j - i - 1) + c)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def cast_pattern(names):
    tag = r"(?:struct\s+\w+|enum\s+\w+|union\s+\w+)"
    extra = ""
    if names:
        extra = "|" + "|".join(sorted(names, key=len, reverse=True))
    name = "(?:" + tag + "|" + KEYWORDS + "|" + KNOWN + extra + ")"
    qual = r"(?:(?:const|volatile)\s+)*"
    return re.compile(r"\(\s*" + qual + name +
                      r"(?:\s+(?:const|volatile))*\s*"
                      r"(?:\*\s*(?:(?:const|volatile)\s*)?)*\)\s*"
                      r"(?=[\w(&*~!+\-])")


def find_casts(root, path, pattern):
    text = blank(read(os.path.join(root, path)))
    found = []
    for m in pattern.finditer(text):
        before = text[max(0, m.start() - 12):m.start()]
        if re.search(r"\b(sizeof|_Alignof|offsetof)\s*$", before):
            continue
        found.append((text.count("\n", 0, m.start()) + 1,
                      re.sub(r"\s+", " ", m.group(0).strip())))
    return found


def main():
    root = sys.argv[1]
    files = source_files(root)
    pattern = cast_pattern(typedef_names(root, files))
    total = 0
    for path in files:
        for line, text in find_casts(root, path, pattern):
            total += 1
            if len(sys.argv) > 2 and sys.argv[2] == "list":
                print("%s:%d: %s" % (path, line, text))
    print("check_casts: %d casts (limit %d)" % (total, LIMIT))
    if total > LIMIT:
        print("check_casts: too many casts: remove the new ones")
        return 1
    if total < LIMIT:
        print("check_casts: lower LIMIT in tests/check_casts.py to %d" % total)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
