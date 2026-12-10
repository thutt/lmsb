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

# This program audits the text of every manual of the in-editor help
# (worklist item C207).  It makes the text of each manual with the
# generator scripts/docgen/mktext.py and checks the text itself, not only
# the files.  Usage:
#
#     python3 -I -B audit_manuals.py SOURCE-TREE
#     python3 -I -B audit_manuals.py --selftest
#
# The checks, each fault is reported as "ID manual: text":
#
#   W1  A line is wider than 78 columns.
#   T1  A cell of a table runs into the gap between two columns.
#   T2  The text of a table cell is not the text of the source cell (words
#       lost, moved to another column or to a line of their own at the
#       left margin).
#   T3  A cell wraps although the table does not use the width of the
#       page: the continuation would have fitted on one line.
#   M1  A mark of the source is left in the text: {c:, {k:, {x:, {n:, {i:
#       and the others, or a line which begins with a directive such as
#       .h1, .table or .end.
#   L1  A link [[TOPIC]] has no topic.
#   L2  A cross reference names a section which the manual does not have.
#   H1  A manual has no headline, a headline without a title, two
#       headlines of the same title at one level of a manual, or a level
#       that is skipped (a .h3 with no .h2 above it).
#   K1  A keycap is not the name of a key (modifiers and a key of the
#       keyboard, as the key tables name them).
#   K2  A keycap of a function key with Ctrl, Shift or Alt is not bound in
#       the key tables.
#   B1  A boolean is described as "1 or 0", "yes or no", "on or off", or
#       "1 for ..." and "0 for ...": a boolean is true or false.
#
# The option --selftest feeds each check a text with its fault and shows
# that a good text passes.  The status is 1 when anything is reported.

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIMIT = 78
LINK = re.compile(r"\[\[([^\[\]]{1,80})\]\]")
MARK = re.compile(r"\{[a-zA-Z]+:")
DIRECTIVE = re.compile(r"^\.(h[1-4]|ix|table|rows|code|end|note|caution|"
                       r"behavior|doc|include|if|endif)\b")
SECTION = re.compile(r"(?<!\.txt, )[Ss]ection (\d+(?:\.\d+){0,3})\b"
                     r"(?:\s+\([^)]*\))?(\s+of\s+\[\[([^\[\]]*)\]\])?")
BOOLEANS = (
    (re.compile(r"(?<![\w.])1 or 0(?!\w|\.\d)"), "1 or 0"),
    (re.compile(r"(?<![\w.])0 or 1(?!\w|\.\d)"), "0 or 1"),
    (re.compile(r"\byes or no\b", re.I), "yes or no"),
    (re.compile(r"\bon or off\b", re.I), "on or off"),
    (re.compile(r"(?<![\w.])1 for [^.]{0,60}?(?<![\w.])0 for\b"),
     "1 for ... 0 for"),
    (re.compile(r"(?<![\w.])0 for [^.]{0,60}?(?<![\w.])1 for\b"),
     "0 for ... 1 for"),
)
MODIFIERS = ("Shift", "Ctrl", "Alt")
NAMED = ("Backspace", "Del", "Down", "End", "Enter", "Esc", "Home", "Ins",
         "Left", "Menu", "PgDn", "PgUp", "Right", "Space", "Tab", "Up",
         "space", "minus", "plus", "star", "comma", "period", "slash",
         "backslash", "bracketleft", "bracketright")
# A command which switches a state is described as it is used: "Switch
# backups on or off" is no boolean value.
SWITCH = re.compile(r"\b(switch|switches|turn|turns|toggle|toggles)\b",
                    re.I)
# Keycaps which name a key that the default key tables do not bind, and are
# right: the example of a key for the user's table, and the keys which a
# window manager takes.
UNBOUND_OK = (("mac-copyright", "alt-f11"), ("mac-s1_keys", "alt-f5"),
              ("mac-s1_keys", "alt-f6"))
# Text of the manuals that quotes a message of the program, which is as the
# program writes it.
BOOLEAN_OK = (("prog-state-files", "must be 0 or 1"),)
FUNCTION = re.compile(r"F([1-9]|1[0-9]|2[0-4])$")


def fold(text):
    return " ".join(text.lower().split())


def check_width(name, lines):
    problems = []
    for line in lines:
        if len(line) > LIMIT:
            problems.append("W1 %s: %d columns: %s"
                            % (name, len(line), line[:40]))

    return problems


def check_marks(name, lines):
    problems = []
    for line in lines:
        if MARK.search(line) is not None or \
                DIRECTIVE.match(line) is not None:
            problems.append("M1 %s: a mark of the source: %s"
                            % (name, line.strip()[:60]))

    return problems


def key_base(base):
    if len(base) == 1 and base.isprintable() and base != " ":
        return True
    if base in NAMED or FUNCTION.match(base) is not None:
        return True
    if base.startswith("Keypad-"):
        return key_base(base[7:]) and len(base) > 7

    return False


def key_split(name):
    """The modifiers and the base of a keycap, or None if it is no key."""
    rest = name
    mods = []
    while True:
        for modifier in MODIFIERS:
            prefix = modifier + "-"
            if rest.startswith(prefix) and len(rest) > len(prefix):
                mods.append(modifier)
                rest = rest[len(prefix):]
                break
        else:
            break
    if len(set(mods)) != len(mods):
        return None
    if not key_base(rest):
        return None

    return mods, rest


def check_keys(name, text, bound):
    """The keycaps {k:...} of the source of a paragraph or a cell."""
    problems = []
    for match in re.finditer(r"\{k:((?:[^{}]|\{\{|\}\})*)\}", text):
        cap = match.group(1).replace("{{", "{").replace("}}", "}")
        found = key_split(cap)
        if found is None:
            if cap in MODIFIERS:
                continue
            problems.append("K1 %s: {k:%s} is no key name" % (name, cap))
            continue
        mods, base = found
        if mods != [] and FUNCTION.match(base) is not None and \
                cap.lower() not in bound and \
                (name, cap.lower()) not in UNBOUND_OK:
            problems.append("K2 %s: {k:%s} is not bound in the key tables"
                            % (name, cap))

    return problems


def check_booleans(name, text):
    problems = []
    for pattern, shown in BOOLEANS:
        for match in pattern.finditer(text):
            around = text[max(0, match.start() - 30):match.end() + 30]
            if any(n == name and w in around for n, w in BOOLEAN_OK):
                continue
            if shown == "on or off" and SWITCH.search(
                    text[max(0, match.start() - 60):match.start()]):
                continue
            problems.append("B1 %s: \"%s\" in: %s"
                            % (name, shown, " ".join(around.split())))

    return problems


def check_headings(name, items):
    """ITEMS are ("h", level, number, title) of one manual."""
    problems = []
    heads = [i for i in items if i[0] == "h"]
    if heads == []:
        return ["H1 %s: the manual has no headline" % name]
    seen = {}
    previous = 0
    for _h, level, number, title in heads:
        if plain_title(title) == "":
            problems.append("H1 %s: the headline %s has no title"
                            % (name, number))
        if level > previous + 1:
            problems.append("H1 %s: the headline %s skips a level"
                            % (name, number))
        previous = level
        parent = number.rsplit(".", 1)[0] if "." in number else ""
        key = (parent, level, fold(plain_title(title)))
        if key in seen:
            problems.append("H1 %s: the headline %s and %s have the same "
                            "title %s" % (name, seen[key], number,
                                          plain_title(title)))
        else:
            seen[key] = number

    return problems


def plain_title(title):
    return re.sub(r"\{[a-zA-Z]+:([^{}]*)\}", r"\1", title).strip()


def split_cell_lines(lines, sizes, heading, count):
    """Rows of a table in plain columns: for each row the list of lines
    cut into cells, and the lines whose cells run over a gap."""
    starts = []
    pos = 2
    for size in sizes:
        starts.append(pos)
        pos += size + 2
    rows = []
    current = []
    over = []
    dashed = False
    body = [ln for ln in lines
            if ln.strip() != "" and ln.strip(" -") != ""]
    tall = heading_rows_tall(lines) or len(body) != count
    for line in lines:
        if line.strip() == "":
            if current:
                rows.append(current)
                current = []
            continue
        if line.strip(" -") == "" and heading and not dashed:
            dashed = True
            if current:
                rows.append(current)
                current = []
            continue
        cells = []
        for i, start in enumerate(starts):
            end = start + sizes[i]
            if i + 1 < len(starts) and line[end:starts[i + 1]].strip() != "":
                over.append(line)
            cells.append(line[start:end].strip())
        if len(line) > starts[-1] + sizes[-1]:
            over.append(line)
        current.append(cells)
        if not tall:
            rows.append(current)
            current = []
    if current:
        rows.append(current)

    return rows, over


def heading_rows_tall(lines):
    return any(line.strip() == "" for line in lines)


def check_table(name, lines, sizes, rows, heading, room):
    """LINES are the output of one table in plain columns, SIZES the
    widths of its columns, ROWS the cells of the source as lists of
    words."""
    problems = []
    cut, over = split_cell_lines(lines, sizes, heading, len(rows))
    for line in over:
        problems.append("T1 %s: a cell runs over its column: %s"
                        % (name, line.strip()[:50]))
    if len(cut) != len(rows):
        problems.append("T2 %s: the table has %d rows, the source %d "
                        "(first cell %s)" % (name, len(cut), len(rows),
                                             " ".join(rows[0][0])[:30]))

        return problems
    wrapped = False
    for number, row in enumerate(rows):
        for column in range(len(sizes)):
            got = " ".join(" ".join(line[column] for line in cut[number])
                           .split())
            want = " ".join(" ".join(row[column]).split())
            if got != want:
                problems.append("T2 %s: row %d column %d is \"%s\", the "
                                "source \"%s\"" % (name, number + 1,
                                                   column + 1, got[:40],
                                                   want[:40]))
            if len(cut[number]) > 1 and got != "" and \
                    sum(1 for line in cut[number]
                        if line[column] != "") > 1:
                wrapped = True
    if wrapped and 2 + sum(sizes) + 2 * (len(sizes) - 1) < room:
        problems.append("T3 %s: a cell wraps but the table is %d columns "
                        "wide of %d" % (name, 2 + sum(sizes) + 2 *
                                        (len(sizes) - 1), room))

    return problems


def check_links(name, text, known):
    problems = []
    for match in LINK.finditer(text):
        if fold(match.group(1)) not in known:
            problems.append("L1 %s: the link %s has no topic"
                            % (name, match.group(1)))

    return problems


def check_sections(name, text, own, sections):
    """OWN is the topic of the manual; SECTIONS maps the folded topic of
    a manual to the set of the numbers of its sections."""
    problems = []
    for match in SECTION.finditer(text):
        number = match.group(1)
        topic = fold(match.group(3)) if match.group(2) is not None else own
        have = sections.get(topic)
        if have is not None and number not in have:
            problems.append("L2 %s: %s has no section %s"
                            % (name, topic, number))

    return problems


def load(tree):
    sys.path.insert(0, os.path.join(tree, "scripts", "docgen"))
    import mktext
    directory = os.path.join(tree, "docs", "manual")
    rows = mktext.master_rows(os.path.join(directory, "master.txt"))
    labels = {}
    manuals = [mktext.parse(directory, n, b, t, labels) for n, b, t in rows]

    return mktext, manuals, labels


def bound_keys(tree):
    names = set()
    directory = os.path.join(tree, "macros", "keytables")
    for entry in sorted(os.listdir(directory)):
        if not entry.endswith(".keys"):
            continue
        with open(os.path.join(directory, entry), "r",
                  encoding="ascii") as handle:
            for line in handle:
                match = re.match(r"<([^>]+)>", line)
                if match is not None:
                    names.add(match.group(1).lower())

    return names


def hand_topics(tree):
    names = set()
    directory = os.path.join(tree, "macros", "help")
    if not os.path.isdir(directory):
        return names
    for entry in sorted(os.listdir(directory)):
        if entry.endswith(".hlp"):
            with open(os.path.join(directory, entry), "r",
                      encoding="ascii") as handle:
                for line in handle:
                    if line.startswith(("%topic ", "%alias ")):
                        names.add(fold(line.split(None, 1)[1]))

    return names


def audit(tree):
    mktext, manuals, labels = load(tree)
    renderer = mktext.Renderer(manuals, labels)
    bound = bound_keys(tree)
    known = hand_topics(tree)
    sections = {}
    for manual in manuals:
        known.add(fold(manual.topic))
        known.add(fold("manual " + manual.base))
        sections[fold(manual.topic)] = {s.number for s in manual.sections}
    problems = []
    for manual in manuals:
        name = manual.base
        renderer.current = manual
        renderer.counted = 0
        problems.extend(check_headings(name, manual.items))
        for item in manual.items:
            kind = item[0]
            if kind == "h":
                continue
            if kind == "p":
                raw = item[2]
                lines = renderer.paragraph(item[1], item[2])
                lines = [renderer.text_line(ln) for ln in lines]
                if item[1] == "":
                    renderer.counted = 0
            elif kind == "code":
                lines = renderer.code(item[1])
                renderer.counted = 0
                problems.extend(check_width(name, lines))
                problems.extend(check_booleans(name, " ".join(lines)))
                continue
            else:
                widths, rows, heading = item[1], item[2], item[3]
                raw = " ".join(" ".join(row) for row in rows)
                lines = renderer.table(widths, rows, heading)
                lines = [renderer.text_line(ln) for ln in lines]
                renderer.counted = 0
                sizes = getattr(renderer, "sizes", None)
                if sizes is not None:
                    cells = [[renderer.words(c) for c in row]
                             for row in rows]
                    cells = [[[a.replace(mktext.HOLD, " ") for a in cell]
                              for cell in row] for row in cells]
                    problems.extend(check_table(name, lines, sizes, cells,
                                                heading, LIMIT))
            text = " ".join(lines)
            problems.extend(check_width(name, lines))
            problems.extend(check_marks(name, lines))
            problems.extend(check_links(name, text, known))
            problems.extend(check_sections(name, text, fold(manual.topic),
                                           sections))
            problems.extend(check_keys(name, raw, bound))
            problems.extend(check_booleans(name, text))

    return problems


def selftest():
    failures = 0

    def expect(label, problems, wanted):
        nonlocal failures
        ok = any(p.startswith(wanted) for p in problems) if wanted \
            else problems == []
        if not ok:
            failures += 1
            print("selftest FAILED: %s: %s" % (label, problems))

    expect("a good line", check_width("m", ["short"]), None)
    expect("a wide line", check_width("m", ["x" * 79]), "W1")
    expect("a mark", check_marks("m", ["see {c:x} here"]), "M1")
    expect("a directive", check_marks("m", [".h2 Title"]), "M1")
    expect("a good text", check_marks("m", ["a . note, a {{ brace"]), None)
    expect("a link", check_links("m", "see [[Nothing]]", {"a"}), "L1")
    expect("a known link", check_links("m", "see [[A]]", {"a"}), None)
    expect("a section", check_sections(
        "m", "section 9.1 of [[A]]", "a", {"a": {"1"}}), "L2")
    expect("a section of a file", check_sections(
        "m", "see FILE.txt, section 9", "a", {"a": {"1"}}), None)
    expect("a good section", check_sections(
        "m", "section 1 of [[A]]", "a", {"a": {"1"}}), None)
    expect("a key", check_keys("m", "press {k:Ctrl-Bogus}", set()), "K1")
    expect("a good key", check_keys("m", "{k:Ctrl-S} {k:Enter}", set()),
           None)
    expect("an unbound key", check_keys("m", "{k:Shift-Ctrl-F9}", set()),
           "K2")
    expect("a bound key", check_keys("m", "{k:Shift-Ctrl-F9}",
                                     {"shift-ctrl-f9"}), None)
    expect("a boolean", check_booleans("m", "returns 1 or 0."), "B1")
    expect("a boolean", check_booleans("m", "1 for Yes, 0 for No"), "B1")
    expect("a good boolean", check_booleans("m", "true or false"), None)
    expect("no headline", check_headings("m", []), "H1")
    expect("a double headline", check_headings("m", [
        ("h", 1, "1", "A"), ("h", 2, "1.1", "B"), ("h", 2, "1.2", "B")]),
        "H1")
    expect("a skipped level", check_headings("m", [
        ("h", 1, "1", "A"), ("h", 3, "1.0.1", "B")]), "H1")
    expect("good headlines", check_headings("m", [
        ("h", 1, "1", "A"), ("h", 2, "1.1", "B"), ("h", 2, "1.2", "C")]),
        None)
    good = ["  A       B", "  ------  -------", "  x       one two"]
    rows = [[["A"], ["B"]], [["x"], ["one", "two"]]]
    expect("a good table", check_table("m", good, [6, 7], rows, True, 78),
           None)
    expect("a lost word", check_table("m", good, [6, 7], [
        [["A"], ["B"]], [["x"], ["one", "two", "three"]]], True, 78), "T2")
    over = ["  A       B", "  ------  -----", "  xxxxxxxx one"]
    expect("an overrun", check_table("m", over, [6, 5], [
        [["A"], ["B"]], [["xxxxxxxx"], ["one"]]], True, 78), "T1")
    narrow = ["  A  B", "  -  -----", "  x  one", "     two"]
    expect("a narrow table", check_table("m", narrow, [1, 5], [
        [["A"], ["B"]], [["x"], ["one", "two"]]], True, 78), "T3")
    if failures == 0:
        print("audit_manuals: selftest passed")

    return 1 if failures else 0


def main(argv):
    if len(argv) == 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) != 2:
        sys.stderr.write("usage: audit_manuals.py SOURCE-TREE\n")
        return 2
    problems = audit(os.path.abspath(argv[1]))
    for problem in problems:
        print("audit_manuals: " + problem)
    if problems:
        print("audit_manuals: %d faults" % len(problems))
        return 1
    print("audit_manuals: the manuals are good")

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
