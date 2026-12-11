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

# This program proves that a build did not change the source tree.  Usage:
#
#     tree_guard.py snapshot STATE-FILE
#     tree_guard.py check STATE-FILE
#
# "snapshot" records the size, the time of change and the mode of every file
# and directory of the project directory (the parent of editor) in the state
# file, which is outside the project directory.  "check" compares the project
# directory with the record, prints each file which was created, deleted or
# changed, and exits with a status that is not zero if there is one.  The
# directories .git and .claude are not watched.

import json
import os
import sys

# The root of the repository holds this script two directories down.  In a
# clone the project directory is the parent of the repository.  In a git
# worktree that parent is shared with other worktrees, so the worktree itself
# is the directory to watch.
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if os.path.isfile(os.path.join(REPO, ".git")):
    HERE = REPO
else:
    HERE = os.path.dirname(REPO)
SKIP = (".git", ".claude")


def scan():
    found = {}
    for directory, names, files in os.walk(HERE):
        if directory == HERE:
            names[:] = [n for n in names if n not in SKIP]
        for name in files + names:
            path = os.path.join(directory, name)
            try:
                info = os.lstat(path)
            except OSError:
                continue
            found[path] = [info.st_size, info.st_mtime_ns, info.st_mode]
    return found


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("snapshot", "check"):
        sys.exit("usage: tree_guard.py snapshot|check STATE-FILE")
    command, state = sys.argv[1], sys.argv[2]
    if os.path.abspath(state).startswith(HERE + os.sep):
        sys.exit("tree guard: the state file must be outside the project")

    if command == "snapshot":
        os.makedirs(os.path.dirname(os.path.abspath(state)), exist_ok=True)
        with open(state, "w", encoding="ascii") as out:
            json.dump(scan(), out)
        return 0

    with open(state, encoding="ascii") as reading:
        old = json.load(reading)
    new = scan()
    bad = []
    for path in sorted(set(old) | set(new)):
        if path not in old:
            bad.append("created   " + path)
        elif path not in new:
            bad.append("deleted   " + path)
        elif old[path] != new[path]:
            bad.append("modified  " + path)
    for line in bad:
        print("TREE GUARD:", line)
    print("tree guard: %s" % ("source tree untouched" if not bad
                              else "%d CHANGES" % len(bad)))
    return 1 if bad else 0


sys.exit(main())
