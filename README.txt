lmsb
====

lmsb is a text editor for programmers.  It is a development tool: it is built
from source, and the same source tree is used to change it.  Its macro
language is written in macro files (macros/*.cb), which the program reads at
start-up.

Copyright (c) 2026 Logic Magicians Software

lmsb is free software: you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.  See the file COPYING.


Supported systems
-----------------

The first supported systems are the Debian family: Debian and its
derivatives, such as Ubuntu.  The program needs an X11 display (lmsb draws
its windows with the X11, Xft and fontconfig libraries).  Other systems are
not supported yet.


Packages needed to build
------------------------

On a Debian family system, the packages are:

    sudo apt-get install gcc libc6-dev make binutils pkgconf libx11-dev \
        libxft-dev libfontconfig-dev python3 fontconfig

The list of all the programs, libraries and fonts, with the packages of each
and what is lost without it, is in scripts/prereqs.list.  The optional
packages are for clang (the memory checks), the window tests (xvfb,
xdotool, openbox, x11-apps), the remote files (openssh-client and
openssh-server) and the URL tests (curl).


Build from source
-----------------

The build directory must be outside the source tree and outside the folder
which holds it.  Use a new folder for each build type:

    source scripts/setup -b release /tmp/lmsb-build
    make -j8

The build types are release (for use), debug (for development: the program
writes to the terminal), and the sanitizer types asan, tsan and msan.  The
program is built in the build directory, and the source tree is not changed.

To build and test everything, use:

    scripts/lmsb-build verify

It builds and tests the debug and release types, runs the static analyzer
and the checks of the manuals, and reports each step.  Its help lists the
other commands:

    scripts/lmsb-build help


Install for the local user
--------------------------

The program is installed under your home folder, in ~/.local:

    source scripts/setup -b release /tmp/lmsb-build
    make -j8
    make install PREFIX=$HOME/.local

This puts lmsb, lmsbcb and lmsb-askpass in ~/.local/bin, and the macro files
in ~/.local/share/lmsb/macros.  The folder ~/.local/bin must be in your PATH.
The program finds its macro files beside its own folder, so no setting is
needed.


Install for the whole system
----------------------------

The program is installed under /usr, for all users.  Build it first, as a
user, and then install it as the administrator:

    source scripts/setup -b release /tmp/lmsb-build
    make -j8
    sudo make install PREFIX=/usr

The programs go to /usr/bin and the macro files to /usr/share/lmsb/macros.


Check an install
----------------

    scripts/check-install TREE

This installs into a temporary folder, runs the installed programs, and
removes the folder.  It changes nothing else.


Uninstall
---------

Use the same build directory and the same PREFIX as the install.  The
uninstall removes the files which make install and make install-docs copied,
and the folders which become empty:

    source scripts/setup -b release /tmp/lmsb-build
    make uninstall PREFIX=$HOME/.local        (for the local user)
    sudo make uninstall PREFIX=/usr           (for the whole system)

The folders bin and share of PREFIX are kept, because other programs use
them.
