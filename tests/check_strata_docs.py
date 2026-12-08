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

# This program checks that the Strata documents of the manuals which are kept
# in docs/strata are the ones which the sources in docs/manual make.  Usage:
#
#     python3 -I -B check_strata_docs.py SOURCE-TREE
#     python3 -I -B check_strata_docs.py --selftest
#
# It makes the documents with scripts/mkdocs --documents in a folder of its
# own (nothing is written into the tree) and compares them with the files
# docs/strata/*.doc: a document which is missing, a file which has no source
# and a document which differs are faults.  scripts/keep-docs repairs them.
# The selftest shows that each fault is found on a copy of the tree.

import filecmp
import os
import shutil
import subprocess
import sys
import tempfile


def made(tree, work):
    environment = dict(os.environ)
    environment["LMSB_BUILD_DIR"] = work
    subprocess.check_call(["bash", os.path.join(tree, "scripts", "mkdocs"),
                           "--documents"], env=environment,
                          stdout=subprocess.DEVNULL)
    return os.path.join(work, "docs", "doc")


def names(directory):
    return sorted(n for n in os.listdir(directory) if n.endswith(".doc"))


def compare(tree):
    problems = []
    kept = os.path.join(tree, "docs", "strata")
    with tempfile.TemporaryDirectory() as work:
        fresh = made(tree, work)
        have = names(kept) if os.path.isdir(kept) else []
        want = names(fresh)
        for name in want:
            if name not in have:
                problems.append("docs/strata/%s is missing" % name)
            elif not filecmp.cmp(os.path.join(fresh, name),
                                 os.path.join(kept, name), shallow=False):
                problems.append("docs/strata/%s is out of date" % name)
        for name in have:
            if name not in want:
                problems.append("docs/strata/%s has no source" % name)
    return problems


def selftest(tree):
    failures = 0
    with tempfile.TemporaryDirectory() as copy:
        target = os.path.join(copy, "tree")
        shutil.copytree(tree, target, ignore=shutil.ignore_patterns(
            ".git", "build*", "__pycache__"))
        kept = os.path.join(target, "docs", "strata")
        first = names(kept)[0]
        os.remove(os.path.join(kept, first))
        shutil.copy(os.path.join(kept, names(kept)[0]),
                    os.path.join(kept, "zz-extra.doc"))
        with open(os.path.join(kept, names(kept)[1]), "a") as stale:
            stale.write("x\n")
        found = compare(target)
        for what in ("is missing", "has no source", "is out of date"):
            if not any(what in p for p in found):
                print("check_strata_docs: selftest: no fault '%s'" % what)
                failures += 1
    if failures == 0:
        print("check_strata_docs selftest: every rule fails on its sample")
    return 1 if failures > 0 else 0


def main():
    if sys.argv[1] == "--selftest":
        tree = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        sys.exit(selftest(tree))
    problems = compare(sys.argv[1])
    for line in problems:
        print(line)
    if problems:
        print("check_strata_docs: %d faults; run scripts/keep-docs"
              % len(problems))
        sys.exit(1)
    print("check_strata_docs: the documents in docs/strata are current")


main()
