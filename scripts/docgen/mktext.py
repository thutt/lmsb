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

# This program makes the manuals of lmsb in the text form of the help system
# (worklist item C173): the same sources which mkmanual.py turns into Strata
# documents (docs/manual/*.src, in the order of docs/manual/master.txt) are
# written as one help file, so that a person can read a manual in a read only
# buffer of lmsb (docs/HELP-DESIGN.txt describes the format).  Usage:
#
#     python3 -I -B mktext.py MANUAL-DIRECTORY OUTPUT-DIRECTORY
#
# MANUAL-DIRECTORY is docs/manual; the help files manual-index.hlp,
# manual-program.hlp, manual-macros.hlp and manual-languages.hlp are written
# into OUTPUT-DIRECTORY (macros/help of the build directory).  The output
# depends on the sources only, so two runs make the same bytes.
#
# What it makes:
#
#   - A topic "Manual: TITLE" for every manual of master.txt, with the text
#     of the source set in lines of at most 78 columns: the paragraphs
#     wrapped, the lists with their marks, the code blocks as they are, the
#     tables in plain columns, and the headlines numbered as the Strata
#     documents number them.  The topic has the alias "manual BASENAME" (for
#     example "manual lang-forth"), by which the macros find it.
#   - The references {x:label} and {n:label} become the section sign
#     in words ("section 2.1") and, for a section of another manual, a link
#     to the topic of that manual.
#   - A keycap {k:Ctrl-S} is written <Ctrl-S>, and the words of the program
#     font, bold, italic and underline are the words only.
#   - The topic "Manuals" lists the manuals, and the topic "Manual index"
#     lists the entries of the index (the .ix lines of the sources); each
#     entry is a topic "Index: TERM" with a link to the manual and the
#     section.
#
# The program exits with status 1 and a message when a source has a form it
# does not know, a reference has no label, or a table cannot be set in the
# width.

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import mkmanual  # noqa: E402

WIDTH = 78
NAME_MAX = 80
HOLD = "\x01"
LINK_OPEN = "\x02"
LINK_CLOSE = "\x03"
KINDS = (("prog-", "program", "Program manual", "Manuals of the program"),
         ("mac-", "macros", "Macro module manual",
          "Manuals of the macro modules"),
         ("lang-", "languages", "Language manual",
          "Manuals of the languages"))
INDEX_TITLE = "Index of the manuals"
# The files written: the index and the topics which list the manuals, and
# the manuals of each kind.  A help file may not be larger than the limit of
# a macro file of the program (1000000 bytes), so the manuals are not in one.
FILES = ("index", "program", "macros", "languages")


class TextError(Exception):
    """A source which cannot be made into text."""


def fail(text):
    sys.stderr.write("mktext: " + text + "\n")
    sys.exit(1)


def source_path(directory, base):
    """The path of the source of a manual of the master."""
    if base == "index":
        return os.path.join(directory, "index.src")
    for prefix, kind, _title, _head in KINDS:
        if base.startswith(prefix):
            return os.path.join(directory, kind,
                                base[len(prefix):] + ".src")
    raise TextError("the manual %s has no kind" % base)


def kind_of(base):
    """The index of the kind of a manual in KINDS, or -1 for the index."""
    for number, kind in enumerate(KINDS):
        if base.startswith(kind[0]):
            return number
    return -1


def read_source(path):
    """The lines of a source, with the .include files put in."""
    with open(path, "r", encoding="ascii") as handle:
        lines = handle.read().split("\n")
    out = []
    for line in lines:
        if line.startswith(".include "):
            name = os.path.join(os.path.dirname(path), line[9:].strip())
            out.extend(read_source(name))
        else:
            out.append(line)

    return out


def fold(text):
    """The key of a topic name: lower case, single blanks."""
    return " ".join(text.lower().split())


def plain(text):
    """The words of a text which has commands: {c:word} is word."""
    return mkmanual.plain_text(text)


def matching_brace(text, start):
    """The place of the brace which closes the command whose arguments
    start at START: the first single closing brace (a pair is one brace of
    the text), as mkmanual.py reads it."""
    i = start
    while i < len(text):
        if text.startswith("}}", i):
            i += 2
        elif text[i] == "}":
            return i
        else:
            i += 1
    raise TextError("a command is not closed: %s" % text)


class Section:
    """A headline of a manual: its number, title and manual."""

    def __init__(self, base, level, number, title):
        self.base = base
        self.level = level
        self.number = number
        self.title = title


class Manual:
    """The parsed source of one manual."""

    def __init__(self, number, base, title):
        self.number = number
        self.base = base
        self.title = title
        self.items = []
        self.index = []
        self.sections = []

    @property
    def topic(self):
        return "Manual: " + self.title


def parse(directory, number, base, title, labels):
    """Read a source into items: ("h", level, number, title), ("p", mark,
    text), ("code", lines), ("table", widths, rows, heading) and ("note",
    text).  The labels of its headlines are put in LABELS."""
    path = source_path(directory, base)
    lines = read_source(path)
    manual = Manual(number, base, title)
    counters = [0, 0, 0, 0]
    pos = 0
    paragraph = None
    current = None

    def flush():
        nonlocal paragraph
        if paragraph is not None:
            manual.items.append(("p", paragraph[0], " ".join(paragraph[1])))
            paragraph = None

    def until_end(what, join=False, ncols=0):
        nonlocal pos
        rows = []
        while pos < len(lines):
            line = lines[pos]
            pos += 1
            if line.startswith(".end"):
                return rows
            if join and line[:1] == " " and rows and rows[-1] != "":
                glued = rows[-1] + " " + line.strip()
                cells = mkmanual.split_cells(line)
                if len(cells) > 1 and ncols and \
                        len(mkmanual.split_cells(glued)) == ncols:
                    rows[-1] = glued
                elif len(cells) > 1:
                    rows[-1] = mkmanual.merge_cells(rows[-1], line)
                else:
                    rows[-1] = rows[-1] + " " + line.strip()
            else:
                rows.append(line)
        raise TextError("%s: %s has no .end" % (path, what))

    while pos < len(lines):
        line = lines[pos]
        pos += 1
        if line.startswith("#"):
            continue
        if line.strip() == "":
            flush()
            continue
        if line.startswith("."):
            flush()
            word, _, rest = line.partition(" ")
            rest = rest.strip()
            if word == ".doc":
                continue
            if word in (".h1", ".h2", ".h3", ".h4"):
                level = int(word[2])
                label = None
                match = re.search(r"\s*\[([a-z0-9-]+)\]$", rest)
                if match is not None:
                    label = match.group(1)
                    rest = rest[:match.start()]
                counters[level - 1] += 1
                for deeper in range(level, 4):
                    counters[deeper] = 0
                numbers = ".".join(str(n) for n in counters[:level])
                section = Section(base, level, numbers, plain(rest))
                current = section
                manual.sections.append(section)
                manual.items.append(("h", level, numbers, rest))
                if label is not None:
                    if label in labels:
                        raise TextError("%s: the label %s is used twice"
                                        % (path, label))
                    labels[label] = section
            elif word == ".ix":
                if current is None:
                    raise TextError("%s: .ix before a headline" % path)
                manual.index.append((plain(rest), current))
            elif word == ".code":
                code = [ln.replace("{{", "{").replace("}}", "}")
                        for ln in until_end(".code")]
                manual.items.append(("code", code))
            elif word in (".table", ".rows"):
                widths = [int(w) for w in rest.split()]
                rows = []
                for row in until_end(".table", True, len(widths)):
                    if row.strip() == "" or row.startswith("#"):
                        continue
                    cells = [c.strip() for c in mkmanual.split_cells(row)]
                    if len(cells) != len(widths):
                        raise TextError("%s: a row has %d cells, not %d"
                                        % (path, len(cells), len(widths)))
                    rows.append(cells)
                manual.items.append(("table", widths, rows,
                                     word == ".table"))
            elif word in (".note", ".caution", ".behavior"):
                words = [rest]
                while pos < len(lines) and lines[pos].startswith("  "):
                    words.append(lines[pos].strip())
                    pos += 1
                lead = {".note": "Note.", ".caution": "Caution.",
                        ".behavior": "Behavior of lmsb."}[word]
                manual.items.append(("p", lead + " ", " ".join(words)))
            else:
                raise TextError("%s: the directive %s is not known to the "
                                "text form" % (path, word))
            continue
        match = re.match(r"- (.*)", line)
        if match is not None:
            flush()
            paragraph = ["- ", [match.group(1)]]
            continue
        match = re.match(r"(\d+)\. (.*)", line)
        if match is not None:
            flush()
            paragraph = [match.group(1) + ". ", [match.group(2)]]
            continue
        match = re.match(r"\+ (.*)", line)
        if match is not None:
            flush()
            paragraph = ["+ ", [match.group(1)]]
            continue
        if paragraph is None:
            paragraph = ["", [line.strip()]]
        else:
            paragraph[1].append(line.strip())
    flush()

    return manual


class Renderer:
    """Sets the items of the manuals as text."""

    def __init__(self, manuals, labels):
        self.manuals = {m.base: m for m in manuals}
        self.labels = labels
        self.current = None
        self.counted = 0
        # The widths of the columns of the last table, or None when it was
        # set as paragraphs.
        self.sizes = None

    def reference(self, kind, name):
        """The words of {x:name} or {n:name}, as an unbreakable run
        with the link held together."""
        if name not in self.labels:
            raise TextError("%s: no section has the label %s"
                            % (self.current.base, name))
        section = self.labels[name]
        target = self.manuals[section.base]
        if section.base == self.current.base:
            where = ""
        else:
            where = " of " + LINK_OPEN + target.topic + LINK_CLOSE
        if section.level == 1 and where != "":
            words = LINK_OPEN + target.topic + LINK_CLOSE
        elif kind == "n":
            words = "section " + section.number + where
        else:
            words = "section %s (%s)%s" % (section.number, section.title,
                                           where)
        if kind == "X":
            words = words[0].upper() + words[1:]

        return words

    def inline(self, text):
        """The text of a paragraph or a cell, with the commands resolved.
        A run which must not be broken has HOLD for its blanks."""
        out = []
        pos = 0
        while pos < len(text):
            if text.startswith("{{", pos):
                out.append("{")
                pos += 2
                continue
            if text.startswith("}}", pos):
                out.append("}")
                pos += 2
                continue
            match = re.match(r"\{([a-zA-Z]+):", text[pos:])
            if match is None:
                out.append(text[pos])
                pos += 1
                continue
            end = matching_brace(text, pos + len(match.group(0)))
            name = match.group(1)
            arg = text[pos + len(match.group(0)):end]
            arg = arg.replace("{{", "{").replace("}}", "}")
            pos = end + 1
            if name == "k":
                out.append("<" + arg.replace(" ", HOLD) + ">")
            elif name == "c":
                out.append(arg.replace(" ", HOLD))
            elif name in ("b", "i", "u"):
                out.append(arg)
            elif name in ("x", "X", "n"):
                words = self.reference(name, "".join(arg.split()))
                out.append(self.hold_link(words))
            elif name in ("ref", "fig", "Fig", "p", "tg", "hd", "latex",
                          "eq", "fn"):
                raise TextError("%s: the command {%s:} is not known to the "
                                "text form" % (self.current.base, name))
            else:
                raise TextError("%s: unknown command {%s:}"
                                % (self.current.base, name))

        return "".join(out)

    @staticmethod
    def hold_link(words):
        """Hold the blanks of the names of links, so that a link is on one
        line."""
        def one(match):
            return LINK_OPEN + match.group(1).replace(" ", HOLD) + LINK_CLOSE

        return re.sub("\x02([^\x03]*)\x03", one, words)

    def words(self, text):
        """The atoms of a text: the words, as the wrapper may not break
        them.  Text which looks like a link by itself is made harmless."""
        text = self.inline(text)

        return [finalize(part) for part in text.split()]

    def wrap(self, atoms, first, rest, width=WIDTH, lead_escape=True):
        """Lines of at most width columns from atoms; the first line has
        the lead FIRST, the others REST.  A line of text which would start
        with a number sign or a percent sign (or a backslash before one)
        gets a backslash, which the help file reader drops."""
        def start(lead, shown):
            if lead_escape and lead == "" and (
                    shown[:1] in ("#", "%") or shown[:2] in ("\\#", "\\%")):
                return "\\" + shown

            return shown

        lines = []
        line = first
        used = False
        for atom in atoms:
            shown = atom.replace(HOLD, " ")
            room = len(start("", shown))
            if room > width - len(rest):
                # Too long for any line: break it where it has blanks.
                if HOLD in atom:
                    sub = self.wrap(atom.split(HOLD), line, rest, width,
                                    lead_escape)
                    lines.extend(sub[:-1])
                    line = sub[-1]
                    used = True
                    continue
                raise TextError("%s: the word %s is longer than a line"
                                % (self.current.base, shown))
            if not used:
                line = line + start(first, shown)
                used = True
            elif len(line) + 1 + len(shown) <= width:
                line = line + " " + shown
            else:
                lines.append(line)
                line = rest + start(rest, shown)
        lines.append(line)

        return lines

    def paragraph(self, mark, text):
        """A paragraph, a list item or a note."""
        atoms = self.words(text)
        if mark == "":
            return self.wrap(atoms, "", "")
        if mark == "+ ":
            self.counted += 1
            mark = "%d. " % self.counted
        else:
            self.counted = 0
        indent = "  "

        return self.wrap(atoms, indent + mark, indent + " " * len(mark))

    def code(self, lines):
        """A block of lines as they are, indented when there is room."""
        lines = [escape(ln) for ln in lines]
        longest = max(len(ln) for ln in lines) if lines else 0
        if longest > WIDTH:
            raise TextError("%s: a line of code has %d columns"
                            % (self.current.base, longest))
        indent = " " * min(4, WIDTH - longest)

        return [(indent + ln).rstrip() for ln in lines]

    def table(self, widths, rows, heading):
        """A table in plain columns."""
        self.sizes = None
        cells = [[self.words(c) for c in row] for row in rows]
        count = len(widths)
        need = []
        for column in range(count):
            longest = 1
            for row in cells:
                for atom in row[column]:
                    longest = max(longest, len(atom.replace(HOLD, " ")))
            need.append(longest)
        room = WIDTH - 2 - 2 * (count - 1)
        sizes = list(widths)
        total = sum(sizes)
        if total > room:
            sizes = [max(1, w * room // total) for w in sizes]
        sizes = [max(sizes[i], need[i]) for i in range(count)]
        while sum(sizes) > room:
            candidates = [i for i in range(count) if sizes[i] > need[i]]
            if not candidates:
                return self.stacked(cells, heading)
            widest = max(candidates, key=lambda i: sizes[i])
            sizes[widest] -= 1
        self.sizes = sizes
        # The room which the widths of the source leave is given to the
        # columns whose text does not fit on one line, so that a cell is
        # wrapped only when the page is full.
        natural = []
        for column in range(count):
            natural.append(max(len(" ".join(row[column]).replace(HOLD, " "))
                               for row in cells))
        while sum(sizes) < room:
            hungry = [i for i in range(count) if sizes[i] < natural[i]]
            if not hungry:
                break
            most = max(natural[i] - sizes[i] for i in hungry)
            last = [i for i in hungry if natural[i] - sizes[i] == most][-1]
            sizes[last] += 1
        wrapped = []
        for row in cells:
            wrapped.append([self.wrap(row[i], "", "", sizes[i], False)
                            for i in range(count)])
        tall = any(len(cell) > 1 for row in wrapped for cell in row)
        out = []
        for number, row in enumerate(wrapped):
            height = max(len(cell) for cell in row)
            for line in range(height):
                parts = []
                for i in range(count):
                    text = row[i][line] if line < len(row[i]) else ""
                    parts.append(text.ljust(sizes[i]))
                out.append(("  " + "  ".join(parts)).rstrip())
            if number == 0 and heading:
                out.append("  " + "  ".join("-" * s for s in sizes))
            elif tall and number != len(wrapped) - 1:
                out.append("")

        return out

    def stacked(self, cells, heading):
        """A table which does not fit in plain columns: every row is a
        paragraph, the first cell and then the other cells, each with the
        words of its heading."""
        out = []
        names = [" ".join(c) for c in cells[0]] if heading else None
        rows = cells[1:] if heading else cells
        for row in rows:
            out.extend(self.wrap(row[0], "  ", "  "))
            for column in range(1, len(row)):
                if names is not None and names[column] != "":
                    lead = names[column].replace(HOLD, " ") + ": "
                else:
                    lead = ""
                atoms = row[column]
                if atoms != []:
                    out.extend(self.wrap(atoms, "      " + lead,
                                         "        "))
            out.append("")
        if out:
            out.pop()

        return out

    def manual(self, manual):
        """The lines of the text of a manual."""
        self.current = manual
        self.counted = 0
        out = []
        for item in manual.items:
            kind = item[0]
            if kind == "h":
                level, number, title = item[1], item[2], item[3]
                self.counted = 0
                if level == 1:
                    continue
                heading = escape(number + " " + plain(title))
                if out and out[-1] != "":
                    out.append("")
                out.append(heading)
                out.append(("-" if level == 2 else "~" if level == 3
                            else ".") * len(heading))
                out.append("")
                continue
            if kind == "p":
                out.extend(self.paragraph(item[1], item[2]))
                if item[1] == "":
                    self.counted = 0
                out.append("")
            elif kind == "code":
                out.extend(self.code(item[1]))
                out.append("")
                self.counted = 0
            else:
                out.extend(self.table(item[1], item[2], item[3]))
                out.append("")
                self.counted = 0
        while out and out[-1] == "":
            out.pop()

        return [self.text_line(line) for line in out]

    @staticmethod
    def text_line(line):
        """A line of a help file: the held blanks are blanks."""
        return line.replace(HOLD, " ")


def master_rows(path):
    """The lines of the master: (number, basename, title)."""
    rows = []
    with open(path, "r", encoding="ascii") as handle:
        for line in handle:
            line = line.strip()
            if line == "" or line.startswith("#"):
                continue
            number, base, title = line.split(None, 2)
            rows.append((number, base, title))

    return rows


def escape(text):
    """A text in which a pair of square brackets which a source holds
    does not make a link: the pair is separated by a blank."""
    return text.replace("[[", "[ [")


def finalize(text):
    """The atom of a text: the links which the generator made have their
    brackets, the pairs of the source have none."""
    return escape(text).replace(LINK_OPEN, "[[").replace(LINK_CLOSE, "]]")


def topic_name(text):
    """A name of a topic; it must be usable as one."""
    name = " ".join(text.split())
    if len(name) > NAME_MAX or name == "" or "[" in name or "]" in name:
        raise TextError("the name %r cannot be a topic" % name)

    return name


def make(directory, output):
    """Write the help files of the manuals."""
    rows = master_rows(os.path.join(directory, "master.txt"))
    labels = {}
    manuals = [parse(directory, n, b, t, labels) for n, b, t in rows]
    seen = {}
    for manual in manuals:
        key = fold(topic_name(manual.topic))
        if key in seen:
            raise TextError("the title %s is used twice" % manual.title)
        seen[key] = manual
    renderer = Renderer(manuals, labels)
    chunks = {name: [] for name in FILES}
    # The manuals.
    for manual in manuals:
        kind = kind_of(manual.base)
        title = INDEX_TITLE if kind < 0 else KINDS[kind][2]
        out = chunks[FILES[0] if kind < 0 else KINDS[kind][1]]
        out.append("%topic " + topic_name(manual.topic))
        out.append("%title " + title)
        out.append("%group Manuals")
        if manual.base != "index":
            out.append("%alias manual " + manual.base)
        out.append("")
        for line in renderer.manual(manual):
            out.append(line)
        out.append("")
    out = chunks[FILES[0]]
    # The topic of the manuals.
    out.append("%topic Manuals")
    out.append("%title The manuals of lmsb")
    out.append("%alias manual")
    out.append("%alias manuals")
    out.append("%alias manual index")
    out.append("%see Manual index")
    out.append("")
    out.extend(["The manuals of lmsb are the documents of the program, of the",
                "macro modules and of the languages.  Each line below is a",
                "link to a manual: Enter shows it.  [[Manual index]] lists",
                "the entries of the index of the manuals.", ""])
    # The headings are the titles of the kinds: the list of the manuals
    # (help.cb) takes the kind of a line from the heading above it.
    for number, kind in enumerate(KINDS):
        out.append(kind[2])
        out.append("-" * len(kind[2]))
        out.append("")
        for manual in manuals:
            if kind_of(manual.base) == number:
                out.append("  [[%s]]" % manual.topic)
        out.append("")
    out.append(INDEX_TITLE)
    out.append("-" * len(INDEX_TITLE))
    out.append("")
    for manual in manuals:
        if manual.base == "index":
            out.append("  [[%s]]" % manual.topic)
    out.append("")
    # The index of the manuals.
    entries = {}
    names = {}
    for manual in manuals:
        for term, section in manual.index:
            key = fold(term)
            if key == "":
                continue
            names.setdefault(key, term)
            places = entries.setdefault(key, [])
            if (manual.base, section.number) not in places:
                places.append((manual.base, section.number))
    out.append("%topic Manual index")
    out.append("%title The entries of the index of the manuals")
    out.append("%group Manuals")
    out.append("%alias index of the manuals")
    out.append("")
    out.extend(["Each line is the entry of the index of the manuals; Enter",
                "shows the manuals and the sections which it names.", ""])
    for key in sorted(entries):
        out.append("  [[Index: %s]]" % topic_name(names[key]))
    out.append("")
    for key in sorted(entries):
        out.append("%topic Index: " + topic_name(names[key]))
        out.append("%title Index entry of the manuals")
        out.append("%group Manual index")
        out.append("")
        out.append("%s is in:" % escape(names[key]))
        out.append("")
        for base, number in entries[key]:
            manual = renderer.manuals[base]
            title = ""
            for section in manual.sections:
                if section.number == number:
                    title = section.title
            out.append("  [[%s]]" % manual.topic)
            line = "section %s: %s" % (number, escape(title))
            out.extend(renderer.wrap(line.split(), "    ", "      "))
        out.append("")
    for name in FILES:
        lines = ["# Generated by scripts/docgen/mktext.py from docs/manual; "
                 "do not edit.", ""] + chunks[name]
        for line in lines:
            if len(line) > 80:
                raise TextError("a line of the output is too long: %s"
                                % line)
        path = os.path.join(output, "manual-%s.hlp" % name)
        with open(path, "w", encoding="ascii", newline="\n") as handle:
            handle.write("\n".join(lines) + "\n")


def main(argv):
    if len(argv) != 3:
        fail("usage: mktext.py MANUAL-DIRECTORY OUTPUT-DIRECTORY")
    try:
        make(argv[1], argv[2])
    except (TextError, mkmanual.SourceError, OSError) as error:
        fail(str(error))

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
