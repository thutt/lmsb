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

# This program checks the hardening of a program (item B22, task 4).  Usage:
#
#     python3 -I -B check_hardening.py PROGRAM...
#
# For each program it runs readelf and fails unless
#
#   - the file header says Type: DYN, which is what a position independent
#     executable is (a program which is not one says EXEC);
#   - the program refers to __stack_chk_fail, the function of the stack
#     protector, which means that it was built with one;
#   - the program has a relocation table which is read-only after the start
#     (GNU_RELRO) and no lazy binding (BIND_NOW).

import subprocess
import sys


def readelf(option, path):
    result = subprocess.run(["readelf", option, "--wide", path],
                            stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, universal_newlines=True)
    if result.returncode != 0:
        print("check_hardening: readelf failed on %s: %s" %
              (path, result.stderr.strip()))
        sys.exit(1)
    return result.stdout


def check(path):
    problems = []
    header = readelf("-h", path)
    kinds = [line.split()[1] for line in header.split("\n")
             if line.strip().startswith("Type:")]
    if kinds != ["DYN"]:
        problems.append("the type of the file is %s, not DYN (not a PIE)" %
                        (kinds[0] if kinds else "unknown"))
    symbols = readelf("-s", path)
    if "__stack_chk_fail" not in symbols:
        problems.append("no reference to __stack_chk_fail (no stack "
                        "protector)")
    segments = readelf("-l", path)
    if "GNU_RELRO" not in segments:
        problems.append("no GNU_RELRO segment")
    dynamic = readelf("-d", path)
    if "BIND_NOW" not in dynamic and "NOW" not in dynamic:
        problems.append("no BIND_NOW flag (lazy binding)")
    return problems


def main():
    bad = 0
    for path in sys.argv[1:]:
        problems = check(path)
        for problem in problems:
            print("check_hardening: %s: %s" % (path, problem))
        if problems:
            bad += 1
        else:
            print("check_hardening: %s: PIE, stack protector, relro, now" %
                  path)
    return 1 if bad != 0 or len(sys.argv) < 2 else 0


if __name__ == "__main__":
    sys.exit(main())
