Copyright (c) 2026 Logic Magicians Software

lmsb is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option)
any later version.

lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
details.

You should have received a copy of the GNU General Public License along
with lmsb.  If not, see <https://www.gnu.org/licenses/>.

Characters, terminals and fonts
===============================

lmsb has its own X window (worklist B19), so these programs now serve to compare
fonts and characters, and as a reference for a terminal mode, if one is added.

show-characters.sh shows the characters which lmsb may use in a series of
terminal programs and fonts.

  ./show-characters.sh              Install what is missing (this asks for
                                    your sudo password), then start.
  ./show-characters.sh show         Show the pages in the terminal you are
                                    using now.
  ./show-characters.sh help         All commands and keys.

In a window: space shows the next page, t the next terminal, f the next
font, q quits.  The page stays the same when the terminal or font changes.

Terminals:  xterm, urxvt, st, xfce4-terminal, lxterminal, qterminal, sakura,
terminator, alacritty and kitty.  Those of GNOME, KDE and MATE are left out,
and so is ghostty.  Terminals which need Wayland are left out, because lmsb
uses X.

Fonts:  DejaVu Sans Mono, Liberation Mono, Noto Sans Mono, Hack, JetBrains
Mono, Fira Code, Cascadia Mono, Inconsolata and Terminus.

The program installs packages with apt-get, so installing works on Debian
and related systems.  It keeps its terminal settings in a temporary
directory, except that kitty is run without a configuration and urxvt, st,
xterm and alacritty are given their settings on the command line.  X
resources which you have set still apply to xterm and urxvt.

Screenshots
  screenshots/ holds a picture of each of the 8 pages in each terminal and
  font, named TERMINAL/FONT-PAGE.png.  Open screenshots/index.html in a
  browser to compare them.  They were taken on a virtual X display.

  capture-screenshots.sh takes the pictures.  Its first lines give the usage
  and the programs it needs.  make-gallery.py writes the index.html:

    python3 -I make-gallery.py screenshots

When looking
  - Many terminals draw lines and blocks themselves, so these may look the
    same in every font.
  - A character which a font lacks may be borrowed from another font.  Page 1
    lists the characters which the font itself lacks.
