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

# This program checks the manual of the settings (worklist item C117e).
# Usage:
#
#     python3 -I -B check_settings_manual.py SOURCE-TREE
#     python3 -I -B check_settings_manual.py --selftest
#
# The settings that the program knows are the keys of the table
# known_keys in src/config.c, the three families of keys that the program
# accepts by their first part (colors::role::NAME, tabs::EXTENSION and the
# forms lang::NAME::PARAMETER, lang::ext::EXTENSION and lang::file::NAME),
# and the parameters of lang::NAME::PARAMETER.  The manual of the settings
# is docs/manual/program/settings.src.  The program fails (status 1) unless
#
#   K1  every key of the table is named as {c:KEY} in the first cell of a
#       row of a table of settings in the manual;
#   K2  every family of keys is named in the same way, with the word NAME or
#       EXTENSION in place of the variable part;
#   K3  every parameter of lang::NAME::PARAMETER is named as {c:PARAMETER} in
#       the first cell of a row of the table of the parameters;
#   K4  no row of the tables names a key or a parameter that the program
#       does not know;
#   K5  every key of the table is the first word of a line of the table of
#       the keys of docs/CONFIG-FORMAT.txt (item C151).
#
# The selftest makes a small source and a small manual for each rule and shows
# that the rule fails on it.

import os
import re
import sys

KEY_TABLE = re.compile(
    r"known_keys\s*\[\s*\]\s*=\s*\{(.*?)\n\};", re.S)
KEY_ROW = re.compile(r'\{\s*"([a-z_][a-z_0-9:]*)"\s*,\s*KEY_[A-Z]+')
FAMILY = re.compile(
    r'static\s+const\s+struct\s+key_info\s+(role|tabs|lang)_info\s*=\s*'
    r'\{\s*"([a-z_:]+)"')
PARAMETERS = re.compile(
    r"parameters\s*\[\s*\]\s*=\s*\{(.*?)\};", re.S)
CODE = re.compile(r"\{c:((?:[^{}]|\{\{|\}\})*)\}")
HEADING = re.compile(r"^(Setting|PARAMETER)\s*\|")


def read(path):
    """Return the text of a file."""
    with open(path, encoding="utf-8") as handle:
        return handle.read()


def program_keys(source):
    """Return the keys, the family words and the parameters of the program."""
    found = KEY_TABLE.search(source)
    keys = KEY_ROW.findall(found.group(1)) if found else []
    families = {}
    for kind, prefix in FAMILY.findall(source):
        families[kind] = prefix
    found = PARAMETERS.search(source)
    parameters = re.findall(r'"([a-z0-9-]+)"', found.group(1)) if found else []
    return keys, families, parameters


def expected_families(families):
    """Return the forms of the families as the manual writes them."""
    forms = []
    if "role" in families:
        forms.append(families["role"] + "NAME")
    if "tabs" in families:
        forms.append(families["tabs"] + "EXTENSION")
    if "lang" in families:
        forms.append(families["lang"] + "NAME::PARAMETER")
        forms.append(families["lang"] + "ext::EXTENSION")
        forms.append(families["lang"] + "file::NAME")
    return forms


def first_cells(manual):
    """Return the words of the first cells of the tables of the manual.

    The result is two lists: the words of the tables whose heading starts
    with Setting, and those of the tables whose heading starts with
    PARAMETER."""
    settings = []
    parameters = []
    kind = None
    first = True
    rows = []
    for line in manual.split("\n"):
        if line.startswith(".table"):
            kind = "table"
            first = True
            continue
        if line.startswith(".end"):
            kind = None
            continue
        if kind is None:
            continue
        if first:
            first = False
            found = HEADING.match(line)
            kind = {"Setting": "setting", "PARAMETER": "parameter"}.get(
                found.group(1) if found else "", "other")
            continue
        if line.startswith(" |") or line.startswith("|"):
            continue
        if line.startswith(" "):
            if rows and rows[-1][1] is not None and " | " not in rows[-1][1]:
                rows[-1][1] += " " + line.strip()
            continue
        rows.append([kind, line])
    for kind, text in rows:
        if " | " not in text:
            continue
        cell = text.split(" | ", 1)[0]
        words = [w.replace("{{", "{").replace("}}", "}")
                 for w in CODE.findall(cell)]
        if kind == "setting":
            settings.extend(words)
        elif kind == "parameter":
            parameters.extend(words)
    return settings, parameters


def config_format_keys(text):
    """Return the keys at the start of the lines of the format document."""
    return set(re.findall(r"^  ([a-z_][a-z_0-9:]*)(?:\s|$)", text, re.M))


def check(source, manual, config_format=None):
    """Return the problems of the manual against the source of the program."""
    keys, families, parameters = program_keys(source)
    named, named_parameters = first_cells(manual)
    problems = []
    if not keys:
        problems.append("K0 the table known_keys was not found")
    for key in keys:
        if key not in named:
            problems.append("K1 %s is not named in the settings manual" % key)
    for form in expected_families(families):
        if form not in named:
            problems.append("K2 %s is not named in the settings manual" % form)
    for name in parameters:
        if name not in named_parameters:
            problems.append("K3 the parameter %s is not named" % name)
    if config_format is not None:
        listed = config_format_keys(config_format)
        for key in keys:
            if key not in listed:
                problems.append("K5 %s is not in docs/CONFIG-FORMAT.txt"
                                % key)
    known = set(keys) | set(expected_families(families))
    for name in named:
        if name not in known:
            problems.append("K4 the manual names %s, which is not known"
                            % name)
    for name in named_parameters:
        if name not in parameters:
            problems.append("K4 the manual names the parameter %s, which is "
                            "not known" % name)
    return problems


SAMPLE_SOURCE = """
static const struct key_info known_keys[] = {
    { "font::size", KEY_NUMBER, 6, 48 },
    { "backup", KEY_BOOL, 0, 0 },
    { "backup::dir", KEY_STRING, 0, 0 }
};
static const struct key_info role_info = { "colors::role::", KEY_COLORS, 0, 0 };
static const struct key_info tabs_info = { "tabs::", KEY_WORDS, 1, 1000 };
static const struct key_info lang_info = { "lang::", KEY_STRING, 0, 0 };
    static const char *const parameters[] = {
        "tabs", "use-tabs"
    };
"""

SAMPLE_MANUAL = """
.table 24 36
Setting | Values, default and use
{c:font::size} | Number.
{c:backup} | Boolean.
{c:backup::dir} | Text.
{c:colors::role::NAME} | Colors.
{c:tabs::EXTENSION} | Numbers.
{c:lang::NAME::PARAMETER} | Text.
{c:lang::ext::EXTENSION} | Text.
{c:lang::file::NAME} | Text.
.end
.table 24 36
PARAMETER | Value
{c:tabs} | Whole.
{c:use-tabs} | Boolean.
.end
"""


SAMPLE_FORMAT = """
  font::size         number    Points.
  backup             boolean   Backups.
  backup::dir        text      The directory.
"""


def selftest():
    """Show that every rule fails on its sample."""
    good = check(SAMPLE_SOURCE, SAMPLE_MANUAL, SAMPLE_FORMAT)
    if good:
        print("selftest: a good sample is reported: %s" % good)
        return 1
    samples = (
        ("K1", SAMPLE_MANUAL.replace("{c:backup::dir} | Text.\n", "")),
        ("K2", SAMPLE_MANUAL.replace("{c:lang::file::NAME} | Text.\n", "")),
        ("K3", SAMPLE_MANUAL.replace("{c:use-tabs} | Boolean.\n", "")),
        ("K4", SAMPLE_MANUAL.replace(
            "{c:backup} | Boolean.\n",
            "{c:backup} | Boolean.\n{c:nosuch::key} | Text.\n")),
        ("K4", SAMPLE_MANUAL.replace(
            "{c:use-tabs} | Boolean.\n",
            "{c:use-tabs} | Boolean.\n{c:nosuch} | Text.\n")),
    )
    for rule, manual in samples:
        if not any(p.startswith(rule) for p in check(SAMPLE_SOURCE, manual)):
            print("selftest: rule %s did not fail" % rule)
            return 1
    if not any(p.startswith("K5") for p in check(
            SAMPLE_SOURCE, SAMPLE_MANUAL,
            SAMPLE_FORMAT.replace("  backup::dir", "  nothing"))):
        print("selftest: rule K5 did not fail")
        return 1
    if not any(p.startswith("K0") for p in check("", SAMPLE_MANUAL)):
        print("selftest: rule K0 did not fail")
        return 1
    print("check_settings_manual selftest: every rule fails on its sample")
    return 0


def main(argv):
    """Check the manual of a source tree, or run the selftest."""
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        print(__doc__ or "usage: check_settings_manual.py SOURCE-TREE")
        return 2
    tree = argv[1]
    source = read(os.path.join(tree, "src", "config.c"))
    manual = read(os.path.join(tree, "docs", "manual", "program",
                               "settings.src"))
    config_format = read(os.path.join(tree, "docs", "CONFIG-FORMAT.txt"))
    problems = check(source, manual, config_format)
    for problem in problems:
        print("settings manual: %s" % problem)
    if problems:
        return 1
    keys, families, parameters = program_keys(source)
    print("check_settings_manual: %d keys, %d families and %d parameters "
          "are in the manual" % (len(keys), len(expected_families(families)),
                                 len(parameters)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
