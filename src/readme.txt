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

The source of lmsb
==================

Language and tools: C99, built with make and pkg-config.  The warnings are
as strict as gcc allows (see the Makefile) and are errors.  The build needs the
development packages of Xlib, Xft and fontconfig (Debian: libx11-dev,
libxft-dev, libfontconfig-dev); scripts/check-tools lists what is missing.

The build never writes into the source tree.  See docs/BUILD.txt:

  cd editor
  source scripts/setup /tmp/lmsb-build  Prepare the shell (once).
  lmsb-build                            Build into /tmp/lmsb-build/debug.
  lmsb-build verify                     Debug and release, tests, tree guard.
  /tmp/lmsb-build/debug/lmsb            Run lmsb in an X session.  Alt-X leaves.

What there is
-------------

The files of this directory, the layers they form and the boundaries between
them are in the manual docs/manual/program/architecture.src.

Fonts
-----

lmsb uses any font which fontconfig knows.  It starts with the first of these
which is installed: Liberation Mono, Cousine, Nimbus Mono PS, DejaVu Sans
Mono, FreeMono, Noto Sans Mono, Courier Prime (see editor/fonts/findings.txt
for why).  A font has to have the characters of ordinary text (space to
tilde); others, such as fonts of emoji, are not offered.

F10 opens the font menu.  Up, Down, PgUp, PgDn, Home and End choose a family,
Enter uses it, Left and Right (or - and +) change the size by one point from 6
to 48, and Esc closes the menu.  A new font draws the whole screen again.  The
window keeps its size in pixels, so the number of columns and rows changes.  A
character which the font lacks is borrowed from another font by fontconfig,
and the lines and blocks are drawn by lmsb.

Known limits of this version
----------------------------

  - The choice of font is not kept between runs (worklist C13, configuration).
  - The menu is a demonstration; a menu system for lmsb is to be designed.
  - The mouse reports presses, releases and motion with a button down.  The
    X selections (primary and clipboard) are not yet owned by lmsb.
  - Tested on a virtual X display (Xvfb) without a window manager, with
    keys sent by xdotool.  Not yet tested under a window manager.
