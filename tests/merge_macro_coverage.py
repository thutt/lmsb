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

# This program merges the counts of the window scripts into the report of the
# macros which the unit tests ran (worklist item C212).  Usage:
#
#     python3 -I -B merge_macro_coverage.py UNIT_REPORT WINDOW_DIR OUT
#
#     python3 -I -B merge_macro_coverage.py --selftest
#
# UNIT_REPORT is the output of lmsbcb --coverage.  WINDOW_DIR is the directory
# which scripts/lmsb-window-coverage made: a file NAME.cov for each window
# script and for the unit tests of C (c-tests.cov); lines "module::macro:LINE:
# ran" (a line which never ran may be there too, as "never"), repeated as
# often as the program ran the module; and the file windows.txt (a line
# "NAME: ran" or "NAME: cannot run in coverage mode: REASON" for each script
# and for the tests).  OUT is the merged report: the
# lines of the unit report, a line which ran in any of the files is "ran", the
# summary line computed again, and, after it, comment lines (they start with
# a number sign) which give the status of each window script and how many
# lines only the window scripts ran.  A line of a window file whose macro is
# not in the unit report (a macro of a test file, say) is counted and left
# out.  The status is 0.

import os
import re
import sys

LINE = re.compile(r"^([A-Za-z_]\w*::[A-Za-z_]\w*):(\d+): (ran|never)$")
SUMMARY = re.compile(r"^lmsbcb: coverage of \d+ macros, \d+ lines, "
                     r"\d+ never run$")


def read_lines(lines):
    """Return a dict (macro, line) -> ran, and the list of the keys in order.

    A line which is not a report line (the summary, a comment) is skipped.
    """
    rows = {}
    order = []
    for text in lines:
        match = LINE.match(text)
        if match is None:
            continue
        key = (match.group(1), int(match.group(2)))
        if key not in rows:
            order.append(key)
            rows[key] = False
        if match.group(3) == "ran":
            rows[key] = True
    return rows, order


def merge(unit_lines, windows):
    """Return (lines of the merged report, the count of lines window-only).

    "windows" is a list of (name, status, lines); the status is the text of
    windows.txt for the script and the lines are the lines of NAME.cov.
    """
    unit, order = read_lines(unit_lines)
    merged = dict(unit)
    only_window = 0
    outside = set()
    for _, _, lines in windows:
        rows, _ = read_lines(lines)
        for key, ran in rows.items():
            if key not in merged:
                outside.add(key[0])
            elif ran and not merged[key]:
                merged[key] = True
                only_window += 1
    never = sum(1 for key in order if not merged[key])
    out = ["%s:%d: %s" % (key[0], key[1], "ran" if merged[key] else "never")
           for key in order]
    macros = len(set(key[0] for key in order))
    out.append("lmsbcb: coverage of %d macros, %d lines, %d never run"
               % (macros, len(order), never))
    for name, status, _ in windows:
        out.append("# window script %s" % status if status.startswith(name)
                   else "# window script %s: %s" % (name, status))
    out.append("# lines run only by a window script: %d" % only_window)
    out.append("# macros of the window runs which are not in the unit "
               "report: %d" % len(outside))
    return out, only_window


def read_windows(directory):
    """Return the list (name, status, lines) of the window scripts."""
    statuses = {}
    names = []
    path = os.path.join(directory, "windows.txt")
    if os.path.exists(path):
        with open(path, "r", encoding="ascii", errors="replace") as f:
            for text in f:
                text = text.rstrip("\n")
                name = text.split(":", 1)[0]
                if name != "" and name not in statuses:
                    names.append(name)
                statuses[name] = text
    result = []
    for name in names:
        lines = []
        cov = os.path.join(directory, name + ".cov")
        if os.path.exists(cov):
            with open(cov, "r", encoding="ascii", errors="replace") as f:
                lines = [line.rstrip("\n") for line in f]
        result.append((name, statuses[name], lines))
    return result


def selftest():
    unit = ["m::a:3: ran", "m::a:4: never", "m::b:2: never",
            "lmsbcb: coverage of 2 macros, 3 lines, 2 never run"]
    windows = [("xone", "xone: ran", ["m::a:4: ran", "m::a:4: never",
                                      "m::z:1: ran", "m::b:2: never"]),
               ("xtwo", "xtwo: cannot run in coverage mode: no count",
                [])]
    out, only = merge(unit, windows)
    assert only == 1, only
    assert out[0] == "m::a:3: ran", out
    assert out[1] == "m::a:4: ran", out
    assert out[2] == "m::b:2: never", out
    assert out[3] == "lmsbcb: coverage of 2 macros, 3 lines, 1 never run", out
    assert "# window script xone: ran" in out, out
    assert "# window script xtwo: cannot run in coverage mode: no count" \
        in out, out
    assert "# lines run only by a window script: 1" in out, out
    assert out[-1].endswith(": 1"), out
    rows, _ = read_lines(out)
    assert len(rows) == 3, rows
    out, only = merge(unit, [])
    assert only == 0 and out[3].endswith("2 never run"), out
    print("merge_macro_coverage: selftest passed")
    return 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 4:
        print("Usage: merge_macro_coverage.py UNIT_REPORT WINDOW_DIR OUT")
        return 2
    with open(argv[1], "r", encoding="ascii") as f:
        unit = [line.rstrip("\n") for line in f]
    out, _ = merge(unit, read_windows(argv[2]))
    with open(argv[3], "w", encoding="ascii") as f:
        for line in out:
            f.write(line + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
