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

# This program writes index.html in a directory of screenshots, so that the
# pictures can be compared in a browser.  Usage:
#
#     python3 -I make-gallery.py SCREENSHOT-DIRECTORY
#
# The directory holds TERMINAL/FONT-PAGE.png, as capture-screenshots.sh
# writes them.

import json
import os
import re
import sys

PAGES = ["Font coverage", "Dialog characters", "Lines and boxes",
         "A mock editor screen", "Scroll bars and buttons",
         "VT100 special graphics", "The whole DOS set",
         "Reading program text"]

TEMPLATE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Terminals and fonts for lmsb</title>
<style>
body { font-family: sans-serif; margin: 1em; background: #ddd; color: #000; }
label { margin-right: 1.5em; }
figure { display: inline-block; vertical-align: top; margin: 0 1em 1em 0; }
figcaption { font-weight: bold; margin-bottom: 0.3em; }
img { display: block; }
</style>
</head>
<body>
<h1>Terminals and fonts for lmsb</h1>
<p>
<label>Page <select id="page"></select></label>
<label>Terminal <select id="terminal"></select></label>
<label>Font <select id="font"></select></label>
<label><input type="checkbox" id="half"> Half size</label>
</p>
<p>Choose "all" for the terminal or for the font to compare them.  The left
and right arrow keys change the page.</p>
<div id="pictures"></div>
<script>
var data = DATA;
function element(id) { return document.getElementById(id); }
function fill(select, values, labels, all) {
    if (all) { select.add(new Option("all", "*")); }
    values.forEach(function (value, i) {
        select.add(new Option(labels[i], value));
    });
}
fill(element("page"), data.pages.map(function (p, i) { return i + 1; }),
     data.pages.map(function (p, i) { return (i + 1) + ". " + p; }), false);
fill(element("terminal"), data.terminals, data.terminals, true);
fill(element("font"), data.fonts, data.fonts, true);
element("font").value = data.fonts.indexOf("dejavu-sans-mono") >= 0 ?
    "dejavu-sans-mono" : data.fonts[0];
element("page").value = "4";
function chosen(id, values) {
    return element(id).value === "*" ? values : [element(id).value];
}
function show() {
    var box = element("pictures");
    var page = element("page").value;
    box.textContent = "";
    chosen("terminal", data.terminals).forEach(function (terminal) {
        chosen("font", data.fonts).forEach(function (font) {
            var name = terminal + "/" + font + "-" + page + ".png";
            var figure = document.createElement("figure");
            var caption = document.createElement("figcaption");
            var image = document.createElement("img");
            caption.textContent = terminal + ", " + font;
            if (data.files.indexOf(name) < 0) {
                caption.textContent += ": no picture";
            } else {
                image.src = name;
                image.alt = caption.textContent;
                image.onload = function () {
                    image.width = element("half").checked ?
                        image.naturalWidth / 2 : image.naturalWidth;
                };
            }
            figure.appendChild(caption);
            figure.appendChild(image);
            box.appendChild(figure);
        });
    });
}
["page", "terminal", "font", "half"].forEach(function (id) {
    element(id).addEventListener("change", show);
});
document.addEventListener("keydown", function (event) {
    var step = { ArrowLeft: -1, ArrowRight: 1 }[event.key];
    if (step && event.target.tagName !== "SELECT") {
        var count = data.pages.length;
        var page = Number(element("page").value);
        element("page").value = (page - 1 + step + count) % count + 1;
        show();
    }
});
show();
</script>
</body>
</html>
"""


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: make-gallery.py SCREENSHOT-DIRECTORY")
    root = sys.argv[1]
    files = []
    fonts = set()
    terminals = []

    for terminal in sorted(os.listdir(root)):
        directory = os.path.join(root, terminal)
        if not os.path.isdir(directory):
            continue
        found = False
        for name in sorted(os.listdir(directory)):
            match = re.match(r"([a-z0-9-]+)-([1-9])\.png$", name)
            if match:
                files.append(terminal + "/" + name)
                fonts.add(match.group(1))
                found = True
        if found:
            terminals.append(terminal)

    data = {"pages": PAGES, "terminals": terminals, "fonts": sorted(fonts),
            "files": files}
    with open(os.path.join(root, "index.html"), "w", encoding="ascii") as out:
        out.write(TEMPLATE.replace("DATA", json.dumps(data, indent=0)))
    print("%d pictures, %d terminals, %d fonts"
          % (len(files), len(terminals), len(fonts)))


main()
