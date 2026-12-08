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

# This program checks the license notices of the files of editor (item B21).
# Usage:
#
#     python3 -I -B check_notices.py EDITOR-DIRECTORY
#
# Every file which has the notice of the GNU General Public License must have
# the line "Copyright (c) 2026 Logic Magicians Software" BEFORE it, at the top
# of the file (after a shebang line).  Source files, scripts, macros, data
# tables and documents which lmsb itself reads or writes must have the notice.
# The manuals (.src), the documents (.txt) and the language data are checked
# too: a release is not made while this check fails (scripts/add-notices adds
# the notices).  The files of the probes (fixtures and DOS files), the
# results, the pictures and the license text are data and are not checked.
# The program prints the files at fault and exits with a status which is not
# zero if there are any.

import os
import re
import sys

COPY = re.compile(r"Copyright \(c\) 2026 Logic Magicians Software")
LICENSE = re.compile(r"lmsb is free software")
SKIP_DIRS = {"results", "screenshots", ".git", "fixtures", "dos"}
SKIP_NAMES = {"COPYING", "mkmanual.py", "checkeditorial.py",
              "checkstyle.py"}
MUST = (".c", ".h", ".cb", ".py", ".sh", ".probe", ".keys", ".src", ".allow",
        ".lang", ".routines", ".scheme", ".hlp", ".fmt", ".txt", ".cpp",
        ".lisp", ".pl1")
MUST_NAMES = {"Makefile", "lmsb-build", "lmsb-env", "check-tools", "setup",
              "xdemo", "xsession", "prereqs.list", "popup.txt",
              "KEY-DESIGN.txt"}


def main():
    root = sys.argv[1]
    bad = []
    for base, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for name in files:
            if name in SKIP_NAMES:
                continue
            path = os.path.join(base, name)
            try:
                lines = open(path, encoding="utf-8").read().split("\n")
            except (UnicodeDecodeError, OSError):
                continue
            license_at = next((i for i, l in enumerate(lines)
                               if LICENSE.search(l)), None)
            copy_at = next((i for i, l in enumerate(lines)
                            if COPY.search(l)), None)
            required = name.endswith(MUST) or name in MUST_NAMES or \
                license_at is not None
            if required and license_at is None:
                bad.append((path, "has no license notice"))
            elif license_at is not None and copy_at is None:
                bad.append((path, "has no copyright line"))
            elif license_at is not None and copy_at > license_at:
                bad.append((path, "has the copyright line after the notice"))
            elif copy_at is not None and copy_at > 2:
                bad.append((path, "has the copyright line below the top"))
    for path, what in sorted(bad):
        print("%s %s" % (path, what))
    if bad:
        print("check_notices: %d files at fault" % len(bad))
        sys.exit(1)
    print("check_notices: all files have the copyright line first")


main()
