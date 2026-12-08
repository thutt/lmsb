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

# This program makes the generated help file of lmsb from the manuals, so
# that no text of the help is written twice (docs/HELP-DESIGN.txt).  Usage:
#
#     python3 -I -B mkhelp.py REFERENCE MANUAL KEYHELP OUTPUT
#
# REFERENCE is docs/MACRO-REFERENCE.txt: every entry of its part 9 becomes the
# topic of a primitive or a macro of the library, with the first example of
# its section which calls it.  MANUAL is docs/PROGRAM-REFERENCE.txt: every
# key of its part 4 gives text to the topic of its command, and every key of
# the configuration file in its part 6 is a topic.  KEYHELP is the file
# macros/keytables/default.help, which gives the short titles and the groups
# of the commands.  OUTPUT is the help file which is written (the format is
# in docs/HELP-DESIGN.txt).  The program exits with status 1 and a message
# when the manuals do not have the shape it expects.

import re
import sys

WIDTH = 80
TITLE_WIDTH = 44
EXAMPLE_LINES = 36

NAME = r"[A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)?"
ENTRY = re.compile(r"^  (" + NAME + r") \((.*)$")
SECTION = re.compile(r"^9\.(\d+)  (.*)$")
BLOCK = re.compile(r"^  \[([A-Za-z0-9_]+)\.(cb|expect)\]$")


def fail(text):
    sys.stderr.write("mkhelp: " + text + "\n")
    sys.exit(1)


def read_lines(path):
    with open(path, encoding="ascii") as handle:
        return handle.read().split("\n")


def first_sentence(text):
    """The first sentence of a text, cut to the width of a title."""
    text = " ".join(text.split())
    end = text.find(". ")
    if end < 0 and text.endswith("."):
        end = len(text) - 1
    if end >= 0:
        text = text[:end + 1]
    if len(text) > TITLE_WIDTH:
        text = text[:TITLE_WIDTH].rsplit(" ", 1)[0]
    return text.rstrip(".,;:").strip()


def escape(line):
    """A body line which starts with a directive or comment character."""
    if line.startswith("%") or line.startswith("#"):
        return "\\" + line
    return line


def cut(line, width=WIDTH):
    return line if len(line) <= width else line[:width]


LINK = "\x01"


def neutral(line):
    """Text of the manuals may hold double brackets (a regular expression
    class, an example); they must not be links, so a blank goes between."""
    return line.replace("[[", "[ [")


class Topic:
    def __init__(self, name):
        self.name = name
        self.title = ""
        self.group = ""
        self.commands = []
        self.aliases = []
        self.see = []
        self.body = []

    def write(self, out):
        out.append("%topic " + self.name)
        if self.title:
            out.append("%title " + self.title)
        if self.group:
            out.append("%group " + self.group)
        for command in self.commands:
            out.append("%command " + command)
        for alias in self.aliases:
            out.append("%alias " + alias)
        for see in self.see:
            out.append("%see " + see)
        for line in self.body:
            if line.startswith(LINK):
                out.append(cut(line[1:]))
            else:
                out.append(escape(cut(neutral(line))))
        out.append("")


# ---- Part 9 of the reference: primitives and macros of the library ----

def part_nine(lines):
    start = next((i for i, l in enumerate(lines)
                  if l.startswith("9  The library")), None)
    stop = next((i for i, l in enumerate(lines)
                 if l.startswith("10  Errors and limits")), None)
    if start is None or stop is None:
        fail("the reference has no part 9")
    return lines[start:stop]


def split_sections(lines):
    """A list of (number, title, lines) for the sections 9.1 and on."""
    sections = []
    for line in lines:
        found = SECTION.match(line)
        if found:
            sections.append((int(found.group(1)), found.group(2), []))
        elif sections:
            sections[-1][2].append(line)
    return sections


def split_blocks(lines):
    """The examples of a section: (file name, text lines) of every .cb."""
    blocks = []
    at = 0
    while at < len(lines):
        found = BLOCK.match(lines[at])
        at += 1
        if not found:
            continue
        text = []
        while at < len(lines) and (lines[at].startswith("      ") or
                                   lines[at] == ""):
            text.append(lines[at][6:] if lines[at] else "")
            at += 1
        while text and text[-1] == "":
            text.pop()
        if found.group(2) == "cb":
            blocks.append((found.group(1), text))
    return blocks


def entries_of(lines):
    """The entries of a section: (name, signature lines, body lines)."""
    entries = []
    pending = []
    at = 0
    while at < len(lines):
        found = ENTRY.match(lines[at])
        if not found or BLOCK.match(lines[at]):
            at += 1
            continue
        signature = [lines[at]]
        depth = lines[at].count("(") - lines[at].count(")")
        at += 1
        while depth > 0 and at < len(lines):
            signature.append(lines[at])
            depth += lines[at].count("(") - lines[at].count(")")
            at += 1
        body = []
        while at < len(lines) and (lines[at].startswith("      ") or
                                   lines[at] == ""):
            body.append(lines[at][2:] if lines[at] else "")
            at += 1
        while body and body[-1] == "":
            body.pop()
        pending.append((found.group(1), signature))
        if body:
            for name, sig in pending:
                entries.append((name, sig, body))
            pending = []
    return entries


def example_for(name, blocks):
    """The lines of the first example which calls the name, or []."""
    call = re.compile(r"(?<![A-Za-z0-9_:])" + re.escape(name) + r" ?\(")
    for _, text in blocks:
        for number, line in enumerate(text):
            if call.search(line) and not line.lstrip().startswith("//"):
                return enclosing(text, number)
    return []


def enclosing(text, number):
    """The macro of the text which holds the line, or the lines round it."""
    head = re.compile(r"^    (static )?(void|int|string|list)\b.*\(")
    first = number
    while first > 0 and not head.match(text[first]):
        first -= 1
    if not head.match(text[first]):
        return text[:EXAMPLE_LINES]
    last = first
    while last < len(text) and text[last] != "    }":
        last += 1
    chosen = text[max(first - 1, 0):last + 1]
    chosen = [l for i, l in enumerate(chosen)
              if not (i == 0 and not l.strip().startswith("//") and
                      not l.strip().startswith("/*"))]
    return chosen[:EXAMPLE_LINES]


def primitive_topics(lines):
    topics = []
    groups = []
    for number, title, section in split_sections(part_nine(lines)):
        group = "Primitives: " + title
        blocks = split_blocks(section)
        members = []
        for name, signature, body in entries_of(section):
            topic = Topic(name)
            topic.title = first_sentence(" ".join(body))
            topic.group = group
            topic.commands.append(name)
            topic.body.extend(signature)
            topic.body.append("")
            topic.body.extend(body)
            example = example_for(name, blocks)
            if example:
                topic.body.append("")
                topic.body.append("  Example (from the reference):")
                topic.body.append("")
                topic.body.extend("    " + l if l else "" for l in example)
            topics.append(topic)
            members.append(topic)
        if not members:
            continue
        index = Topic(group)
        index.title = "The primitives of part 9." + str(number) + " of the " \
            "reference"
        index.group = "Primitives"
        index.body.append("The entries of the section 9." + str(number) +
                          " of the macro reference, " + title + ".")
        index.body.append("")
        for member in members:
            line = "  [[" + member.name + "]]"
            if member.title:
                line = line.ljust(34) + "  " + member.title
            index.body.append(LINK + cut(line))
        topics.append(index)
        groups.append(index)
    top = Topic("Primitives")
    top.title = "The primitives and macros of the library"
    top.group = "Help"
    top.body.append("The macro language has primitives (functions in the "
                    "program) and the macros of")
    top.body.append("the library.  Choose a section; the topic of a "
                    "primitive or a macro is its name.")
    top.body.append("")
    for group in groups:
        top.body.append(LINK + "  [[" + group.name + "]]")
    topics.append(top)
    return topics


# ---- Part 4 and part 6 of the manual: keys and configuration keys ----

def manual_part(lines, number, following):
    start = next((i for i, l in enumerate(lines)
                  if l.startswith(str(number) + "  ")), None)
    stop = next((i for i, l in enumerate(lines)
                 if l.startswith(following + "  ") or
                 l.startswith(following + " ")), None)
    if start is None or stop is None:
        fail("the manual has no part " + str(number))
    return lines[start:stop]


KEYLINE = re.compile(r"^  (<\S.*?>)(?:  +(.*))?$")


def key_entries(lines):
    """The entries of part 4: (key, description lines, command)."""
    entries = []
    at = 0
    while at < len(lines):
        found = KEYLINE.match(lines[at])
        if not found or len(lines[at]) < 27 or lines[at][26 - 1] != " " \
                or lines[at][2] != "<":
            at += 1
            continue
        key = lines[at][2:26].strip()
        text = [lines[at][26:].rstrip()]
        at += 1
        while at < len(lines) and lines[at].startswith(" " * 26) and \
                lines[at].strip() != "":
            text.append(lines[at][26:].rstrip())
            at += 1
        command = ""
        if text and text[-1].startswith("[") and text[-1].endswith("]"):
            command = text.pop()[1:-1]
        if command:
            entries.append((key, text, command))
    return entries


def read_key_help(path):
    """The lines of default.help as (command, group, description)."""
    rows = []
    for line in read_lines(path):
        if line.startswith("#") or line.strip() == "":
            continue
        parts = line.split("|")
        if len(parts) == 3:
            rows.append(tuple(parts))
    return rows


def command_topics(manual, key_help):
    entries = key_entries(manual_part(manual, 4, "5"))
    if len(entries) < 100:
        fail("the manual part 4 has only " + str(len(entries)) + " keys")
    short = {}
    for command, group, description in key_help:
        short.setdefault(command, (group, description))
    topics = {}
    order = []
    for key, text, command in entries:
        word = command.split(" ")[0]
        topic = topics.get(word)
        if topic is None:
            topic = Topic(word)
            topics[word] = topic
            order.append(word)
            topic.variants = []
        if command not in topic.commands:
            topic.commands.append(command)
        if word not in topic.commands:
            topic.commands.append(word)
        topic.variants.append((command, key, text))
    groups = {}
    for word in order:
        topic = topics[word]
        info = short.get(word)
        if info is None:
            for command in topic.commands:
                if command in short:
                    info = short[command]
        if info is not None:
            topic.title = info[1]
            topic.group = "Commands: " + info[0]
            groups.setdefault(topic.group, []).append(topic)
        else:
            topic.group = "Commands: Other"
            groups.setdefault(topic.group, []).append(topic)
        seen = []
        real = [v for v in topic.variants
                if not v[2][0].startswith("Same as ")]
        if not real:
            real = topic.variants[:1]
        for command, key, text in real:
            joined = " ".join(" ".join(text).split())
            if joined in seen:
                continue
            seen.append(joined)
            if len(topic.commands) > 2:
                topic.body.append(command + ":")
                topic.body.extend("  " + l for l in text)
                topic.body.append("")
            else:
                topic.body.extend(text)
                topic.body.append("")
        while topic.body and topic.body[-1] == "":
            topic.body.pop()
        if not topic.title:
            topic.title = first_sentence(" ".join(real[0][2]))
    result = [topics[w] for w in order]
    for name in sorted(groups):
        index = Topic(name)
        index.title = "The commands of the keys, " + name[10:]
        index.group = "Commands"
        for member in groups[name]:
            line = "  [[" + member.name + "]]"
            if member.title:
                line = line.ljust(34) + "  " + member.title
            index.body.append(LINK + cut(line))
        result.append(index)
    top = Topic("Commands")
    top.title = "The commands which keys run"
    top.group = "Help"
    top.body.append("Every key runs a command.  The commands are in groups; "
                    "the topic of a command")
    top.body.append("shows its text and the keys which run it now.")
    top.body.append("")
    for name in sorted(groups):
        top.body.append(LINK + "  [[" + name + "]]")
    result.append(top)
    return result


# A key, its type and, if it fits, the start of its description.
CONFIG = re.compile(r"^  ([a-z][A-Za-z0-9_.:+-]*)\s{2,}(\S+(?: \S+)?)"
                    r"(?:\s{2,}(\S.*))?$")


def config_topics(manual):
    part = manual_part(manual, 6, "7")
    topics = []
    at = 0
    while at < len(part):
        found = CONFIG.match(part[at])
        if not found:
            at += 1
            continue
        if "::" not in found.group(1) and found.group(1) not in (
                "backup", "autosave"):
            at += 1
            continue
        name = found.group(1)
        kind = found.group(2)
        text = [found.group(3).rstrip()] if found.group(3) else []
        at += 1
        while at < len(part) and part[at].startswith(" " * 32) and \
                part[at].strip():
            text.append(part[at][32:].rstrip())
            at += 1
        topic = Topic(name)
        topic.group = "Configuration keys"
        topic.title = first_sentence(" ".join(text))
        topic.body.append("The key " + name + " of the configuration file "
                          "(type: " + kind + ").")
        topic.body.append("")
        topic.body.extend(text)
        topic.body.append("")
        topic.body.append("The file is described in part 6 of the program "
                          "reference and in")
        topic.body.append("docs/CONFIG-FORMAT.txt.")
        topics.append(topic)
    if len(topics) < 20:
        fail("the manual part 6 has only " + str(len(topics)) + " keys")
    index = Topic("Configuration keys")
    index.title = "The keys of the configuration file"
    index.group = "Help"
    for member in topics:
        line = "  [[" + member.name + "]]"
        line = line.ljust(34) + "  " + member.title
        index.body.append(LINK + cut(line))
    topics.append(index)
    return topics


def main():
    if len(sys.argv) != 5:
        fail("usage: mkhelp.py REFERENCE MANUAL KEYHELP OUTPUT")
    reference = read_lines(sys.argv[1])
    manual = read_lines(sys.argv[2])
    key_help = read_key_help(sys.argv[3])
    # The commands come first: a name which is both a command and a primitive
    # keeps the title of the command, and the text of the key comes before the
    # entry of the reference.
    topics = command_topics(manual, key_help)
    topics.extend(primitive_topics(reference))
    topics.extend(config_topics(manual))
    out = ["# Generated by scripts/mkhelp.py from the manuals; do not edit.",
           ""]
    for topic in topics:
        topic.write(out)
    with open(sys.argv[4], "w", encoding="ascii") as handle:
        handle.write("\n".join(out))


main()
