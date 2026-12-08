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

# This program checks the manuals of lmsb (worklist item C117b).  Usage:
#
#     python3 -I -B check_manuals.py SOURCE-TREE [BUILD-DIRECTORY]
#
# It runs the lint of the sources (scripts/docgen/checkmanual.py) and shows
# that every rule of the lint can fail.  With a build directory it checks
# the products of the target docs of the build: a document and a PDF file
# for every source, in the list docs/docs.list.  Without a build directory
# only the lint is run (the target docs needs Strata and is not part of the
# build "all" or of "lmsb-build verify").

import os
import subprocess
import sys


def run(arguments):
    """Run a program with this Python and return its status and output."""
    result = subprocess.run(
        [sys.executable, "-I", "-B"] + arguments, capture_output=True,
        text=True, check=False)
    return result.returncode, result.stdout + result.stderr


def source_names(tree):
    """Return the names of the documents which the sources make."""
    names = []
    for kind, prefix in (("program", "prog-"), ("macros", "mac-"),
                         ("languages", "lang-")):
        directory = os.path.join(tree, "docs", "manual", kind)
        if os.path.isdir(directory):
            for name in sorted(os.listdir(directory)):
                if name.endswith(".src"):
                    names.append(prefix + name[:-4])
    if os.path.isfile(os.path.join(tree, "docs", "manual", "index.src")):
        names.append("index")
    return names


def check_products(tree, build, failures):
    """Check the documents and the PDF files of a build."""
    docs = os.path.join(build, "docs")
    listed = []
    path = os.path.join(docs, "docs.list")
    if not os.path.exists(path):
        failures.append("%s is missing: the build made no manuals" % path)
        return
    with open(path, encoding="ascii") as handle:
        listed = handle.read().split()
    for name in source_names(tree):
        for kind in ("doc", "pdf"):
            relative = "%s/%s.%s" % (kind, name, kind)
            if relative not in listed:
                failures.append("%s is not in docs.list" % relative)
            if not os.path.isfile(os.path.join(docs, relative)):
                failures.append("%s was not made" % relative)
            elif os.path.getsize(os.path.join(docs, relative)) == 0:
                failures.append("%s is empty" % relative)


def main(argv):
    """Run the checks and return the status."""
    if len(argv) < 2:
        print("usage: check_manuals.py SOURCE-TREE [BUILD-DIRECTORY]")
        return 2
    tree = os.path.abspath(argv[1])
    lint = os.path.join(tree, "scripts", "docgen", "checkmanual.py")
    failures = []
    status, output = run([lint, tree])
    print(output.rstrip())
    if status != 0:
        failures.append("the lint of the manuals reports problems")
    status, output = run([lint, "--selftest"])
    print(output.rstrip())
    if status != 0:
        failures.append("a rule of the lint does not fail on its sample")
    if len(argv) > 2:
        check_products(tree, os.path.abspath(argv[2]), failures)
    for line in failures:
        print("check_manuals: " + line)
    if failures:
        return 1
    print("check_manuals: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
