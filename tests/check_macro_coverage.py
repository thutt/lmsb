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

# This program checks the report of the coverage of the macros (worklist item
# C212) and its exceptions file.  Usage:
#
#     python3 -I -B check_macro_coverage.py REPORT EXCEPTIONS
#
#     python3 -I -B check_macro_coverage.py --selftest
#
# REPORT is the output of lmsbcb --coverage (scripts/lmsb-check-macros
# --coverage).  EXCEPTIONS lists the lines which no test runs and which are
# marked "not testable": one line for each, with the macro, the line and a
# reason, as "module::macro LINE reason".  A line "module::macro all COUNT
# reason" marks every line of that macro which never ran; COUNT must be the
# number of those lines, so that the exception goes stale when a test runs
# part of the macro.  The checks are:
# 1. the summary line of the report agrees with the lines of the report (a
#    line which starts with a number sign is a comment: the merged report
#    lists the window scripts so);
# 2. every line of the exceptions file is well formed, has a reason, is not
#    repeated, and names a line which the report gives as "never": a line
#    which runs needs no exception, and a line which is not in the report is
#    stale;
# 3. the count of the lines which never ran and have no exception is printed.
# It is not an error that such lines exist yet: the list is worked off by
# tests.  The status is 1 when a check of 1 or 2 fails.

import re
import sys

LINE = re.compile(r"^([A-Za-z_]\w*::[A-Za-z_]\w*):(\d+): (ran|never)$")
SUMMARY = re.compile(r"^lmsbcb: coverage of (\d+) macros, (\d+) lines, "
                     r"(\d+) never run$")
EXCEPTION = re.compile(r"^([A-Za-z_]\w*::[A-Za-z_]\w*) (\d+) (\S.*)$")
WHOLE = re.compile(r"^([A-Za-z_]\w*::[A-Za-z_]\w*) all (\d+) (\S.*)$")


def read_report(lines):
    """Return (rows, summary) where rows maps (macro, line) to ran or never."""
    rows = {}
    summary = None
    problems = []
    for text in lines:
        if text.startswith("#"):
            continue
        match = LINE.match(text)
        if match is not None:
            key = (match.group(1), int(match.group(2)))
            if key in rows:
                problems.append("report: line repeated: %s:%d" % key)
            rows[key] = match.group(3) == "ran"
            continue
        found = SUMMARY.match(text)
        if found is not None:
            summary = tuple(int(found.group(i)) for i in (1, 2, 3))
            continue
        problems.append("report: not a report line: %s" % text)
    if summary is None:
        problems.append("report: no summary line")
    return rows, summary, problems


def read_exceptions(lines):
    """Return (exceptions, wholes, problems).

    exceptions is a set of (macro, line) keys; wholes maps a macro to the
    count which its line "macro all COUNT reason" gives.
    """
    found = set()
    wholes = {}
    problems = []
    for number, text in enumerate(lines, 1):
        if text.strip() == "" or text.startswith("#"):
            continue
        whole = WHOLE.match(text)
        if whole is not None:
            if whole.group(1) in wholes:
                problems.append("exceptions:%d: repeated: %s all" %
                                (number, whole.group(1)))
            wholes[whole.group(1)] = int(whole.group(2))
            continue
        match = EXCEPTION.match(text)
        if match is None:
            problems.append("exceptions:%d: not 'macro LINE reason': %s"
                            % (number, text))
            continue
        key = (match.group(1), int(match.group(2)))
        if key in found:
            problems.append("exceptions:%d: repeated: %s:%d" % (number,
                                                                key[0],
                                                                key[1]))
        found.add(key)
    return found, wholes, problems


def check(report_lines, exception_lines):
    """Return the list of problems, and the count of lines not excepted."""
    rows, summary, problems = read_report(report_lines)
    exceptions, wholes, more = read_exceptions(exception_lines)
    problems += more
    if summary is not None:
        macros = len(set(macro for macro, _ in rows))
        never = sum(1 for ran in rows.values() if not ran)
        if summary[1] != len(rows):
            problems.append("report: %d lines in the summary, %d in the "
                            "report" % (summary[1], len(rows)))
        if summary[2] != never:
            problems.append("report: %d never run in the summary, %d in the "
                            "report" % (summary[2], never))
        if summary[0] != macros:
            problems.append("report: %d macros in the summary, %d in the "
                            "report" % (summary[0], macros))
    for key in sorted(exceptions):
        if key not in rows:
            problems.append("exceptions: %s:%d is not a line of the report"
                            % key)
        elif rows[key]:
            problems.append("exceptions: %s:%d runs; it needs no exception"
                            % key)
    never_of = {}
    for key, ran in rows.items():
        if not ran:
            never_of[key[0]] = never_of.get(key[0], 0) + 1
    for macro, count in sorted(wholes.items()):
        if never_of.get(macro, 0) == 0:
            problems.append("exceptions: %s all: nothing in it is never run"
                            % macro)
        elif never_of[macro] != count:
            problems.append("exceptions: %s all %d: %d lines never run now"
                            % (macro, count, never_of[macro]))
    unlisted = sum(1 for key, ran in rows.items()
                   if not ran and key not in exceptions and
                   key[0] not in wholes)
    return problems, unlisted


def selftest():
    report = ["m::a:3: ran", "m::a:4: never", "m::b:2: never",
              "lmsbcb: coverage of 2 macros, 3 lines, 2 never run"]
    problems, unlisted = check(report, ["m::b 2 not testable: a stub"])
    assert problems == [], problems
    assert unlisted == 1, unlisted
    problems, unlisted = check(report, ["m::a all 1 not testable: a stub"])
    assert problems == [], problems
    assert unlisted == 1, unlisted
    problems, _ = check(report, ["m::a all 2 stale count"])
    assert any("never run now" in p for p in problems), problems
    problems, _ = check(report, ["m::c all 1 no such macro"])
    assert any("nothing in it" in p for p in problems), problems
    problems, _ = check(report, ["m::a 3 wrong: it runs"])
    assert any("runs" in p for p in problems), problems
    problems, _ = check(report + ["# window script xdemo: ran"], [])
    assert problems == [], problems
    problems, _ = check(report, ["m::c 1 stale: no line"])
    assert any("not a line" in p for p in problems), problems
    problems, _ = check(report, ["m::a 4"])
    assert any("not 'macro LINE" in p for p in problems), problems
    problems, _ = check(report[:3] + ["lmsbcb: coverage of 2 macros, 9 "
                                      "lines, 2 never run"], [])
    assert any("summary" in p for p in problems), problems
    print("check_macro_coverage: selftest passed")
    return 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 3:
        print("Usage: check_macro_coverage.py REPORT EXCEPTIONS")
        return 2
    with open(argv[1], "r", encoding="ascii") as f:
        report_lines = [line.rstrip("\n") for line in f]
    with open(argv[2], "r", encoding="ascii") as f:
        exception_lines = [line.rstrip("\n") for line in f]
    problems, unlisted = check(report_lines, exception_lines)
    for problem in problems:
        print(problem)
    print("check_macro_coverage: %d never-run lines have no exception"
          % unlisted)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
