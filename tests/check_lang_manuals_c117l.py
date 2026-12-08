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

# This program checks the manuals of the languages pascal, lazarus, modula2,
# oberon, ada, eiffel, vhdl, verilog (worklist item C117, unit l) d (item
# C146) and pl1 (item C161) against the data of the languages.  Usage:
#
#     python3 -I -B check_lang_manuals_c117l.py SOURCE-TREE
#     python3 -I -B check_lang_manuals_c117l.py --selftest
#
# Each keycap of a manual must name a key of the default key table.  The
# extensions, the tab stops, the indent step and the use of tabs in a manual
# must be those of macros/lang/NAME.lang, and the abbreviations of the table
# of templates must be the templates of the data file.  The status is 1 when
# something differs.

import os
import re
import sys
import tempfile

LANGUAGES = ("pascal", "lazarus", "modula2", "oberon", "ada", "eiffel", "d",
             "vhdl", "verilog", "prolog", "lisp", "pl1", "systemc",
             "algol68", "forth")
KEYCAP = re.compile(r"\{k:((?:[^{}]|\{\{|\}\})*)\}")
MODIFIERS = ("Shift", "Ctrl", "Alt")
CHARACTERS = {"]": "bracketright", "[": "bracketleft", "/": "slash",
              "\\": "backslash"}


def canonical(name):
    """Return the name of a key in the form of the key table."""
    name = name.replace("{{", "{").replace("}}", "}")
    parts = []
    rest = name
    while True:
        found = False
        for modifier in MODIFIERS:
            prefix = modifier + "-"
            if rest.startswith(prefix) and len(rest) > len(prefix):
                parts.append(modifier)
                rest = rest[len(prefix):]
                found = True
                break
        if not found:
            break
    if parts and rest in CHARACTERS:
        rest = CHARACTERS[rest]
    if rest == "Space":
        rest = "space"
    return "-".join(parts + [rest])


def table_keys(path):
    """Return the keys of the default key table in their canonical form."""
    keys = set()
    with open(path, encoding="ascii") as handle:
        for line in handle:
            match = re.match(r"<([^>]+|>)> ", line)
            if match is not None:
                keys.add(match.group(1))
    return keys


def data_values(path):
    """Return the extensions, templates and numbers of a data file."""
    data = {"extensions": [], "templates": [], "tabs": None,
            "use-tabs": "false", "indent-width": None}
    with open(path, encoding="ascii") as handle:
        for line in handle:
            words = line.split()
            if len(words) == 0 or words[0].startswith("#"):
                continue
            if words[0] == "extensions":
                data["extensions"].extend(words[1:])
            elif words[0] == "extensions-if-first-line" and len(words) > 2:
                data["extensions"].extend(words[2:])
            elif words[0] == "template" and len(words) == 2:
                data["templates"].append(words[1])
            elif words[0] in ("tabs", "use-tabs", "indent-width"):
                data[words[0]] = words[1]
    return data


def table_after(text, label):
    """Return the rows of the first table after the headline label."""
    start = text.index("[" + label + "]")
    start = text.index(".table", start)
    end = text.index(".end", start)
    rows = []
    for line in text[start:end].split("\n")[1:]:
        if line.startswith(" ") and len(rows) > 0:
            rows[-1] += " " + line.strip()
        elif line != "":
            rows.append(line)
    return rows


def check_language(tree, name, keys, failures):
    """Check one manual against its data file."""
    source = os.path.join(tree, "docs", "manual", "languages", name + ".src")
    data = data_values(os.path.join(tree, "macros", "lang", name + ".lang"))
    with open(source, encoding="ascii") as handle:
        text = handle.read()
    for cap in KEYCAP.findall(text):
        if canonical(cap) not in keys:
            failures.append("%s: the key %s is not in the key table" %
                            (name, cap))
    rows = table_after(text, "lang-" + name + "-choice")
    for row in rows:
        if row.startswith("Extensions"):
            names = re.findall(r"\{c:([^}]*)\}", row)
            if sorted(names) != sorted(data["extensions"]):
                failures.append("%s: extensions %s, data %s" %
                                (name, names, data["extensions"]))
    tabs = data["tabs"]
    width = data["indent-width"] if data["indent-width"] else tabs
    for row in table_after(text, "lang-" + name + "-indent"):
        cells = [cell.strip() for cell in row.split("|")]
        if cells[0] == "Tab stops" and cells[1] != tabs:
            failures.append("%s: tab stops %s, data %s" %
                            (name, cells[1], tabs))
        if cells[0] == "Indent step" and cells[1] != width:
            failures.append("%s: indent step %s, data %s" %
                            (name, cells[1], width))
        if cells[0] == "Tabs in the indent" and cells[1] != data["use-tabs"]:
            failures.append("%s: use-tabs %s, data %s" %
                            (name, cells[1], data["use-tabs"]))
    shown = []
    for row in table_after(text, "lang-" + name + "-templates"):
        cells = [cell.strip() for cell in row.split("|")]
        match = re.match(r"\{c:([^}]*)\}$", cells[0])
        if match is not None:
            shown.append(match.group(1))
    if shown != data["templates"]:
        failures.append("%s: templates %s, data %s" %
                        (name, shown, data["templates"]))


SAMPLE_DATA = "extensions pas\ntabs 8\nindent-width 4\ntemplate b\n"
SAMPLE_MANUAL = """.doc The language pascal
.h1 The language pascal [lang-pascal]
.h2 How the language is chosen [lang-pascal-choice]
.table 14 40
Source | Files
Extensions | {c:pas}
.end
.h2 Tab stops and indent [lang-pascal-indent]
.table 20 20
Parameter | Value
Tab stops | 8
Indent step | 4
Tabs in the indent | false
.end
.h2 Templates [lang-pascal-templates]
.table 10 40
Abbreviation | Gives
{c:b} | A block.
.end
Press {k:Alt-w}.
"""


def sample_tree(root, data, manual, table):
    """Write a tree with one language, its manual and a key table."""
    for relative, text in (("macros/lang/pascal.lang", data),
                           ("docs/manual/languages/pascal.src", manual),
                           ("macros/keytables/default.keys", table)):
        path = os.path.join(root, relative)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="ascii") as handle:
            handle.write(text)


def sample_failures(data, manual, table):
    """Return what the check reports for a tree made of the texts."""
    with tempfile.TemporaryDirectory(prefix="check_lang_manuals.") as root:
        sample_tree(root, data, manual, table)
        keys = table_keys(os.path.join(root, "macros", "keytables",
                                       "default.keys"))
        failures = []
        check_language(root, "pascal", keys, failures)
        return failures


def selftest():
    """Show that the check passes a good tree and fails for each fault."""
    table = "<Alt-w> write_buffer\n"
    failed = 0
    good = sample_failures(SAMPLE_DATA, SAMPLE_MANUAL, table)
    if good != []:
        print("selftest: a good sample is reported: %r" % good)
        failed += 1
    faults = (
        ("extension", SAMPLE_DATA.replace("pas", "pp"), SAMPLE_MANUAL, table),
        ("tab stops", SAMPLE_DATA.replace("tabs 8", "tabs 4"),
         SAMPLE_MANUAL, table),
        ("indent step", SAMPLE_DATA.replace("indent-width 4",
                                            "indent-width 2"),
         SAMPLE_MANUAL, table),
        ("use of tabs", SAMPLE_DATA + "use-tabs true\n", SAMPLE_MANUAL,
         table),
        ("template", SAMPLE_DATA + "template c\n", SAMPLE_MANUAL, table),
        ("key", SAMPLE_DATA, SAMPLE_MANUAL, "<Alt-q> write_buffer\n"),
    )
    for name, data, manual, keys in faults:
        if sample_failures(data, manual, keys) == []:
            print("selftest: a wrong %s was not reported" % name)
            failed += 1
    if failed != 0:
        return 1
    print("check_lang_manuals_c117l selftest: every fault is reported")
    return 0


def main():
    """Check the eight manuals and report what differs."""
    if len(sys.argv) == 2 and sys.argv[1] == "--selftest":
        return selftest()
    if len(sys.argv) != 2:
        print("usage: check_lang_manuals_c117l.py SOURCE-TREE",
              file=sys.stderr)
        return 2
    tree = sys.argv[1]
    keys = table_keys(os.path.join(tree, "macros", "keytables",
                                   "default.keys"))
    failures = []
    for name in LANGUAGES:
        check_language(tree, name, keys, failures)
    for failure in failures:
        print("check_lang_manuals_c117l: " + failure)
    if len(failures) == 0:
        print("check_lang_manuals_c117l: the %d manuals agree with the data"
              % len(LANGUAGES))
    return 1 if len(failures) > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
