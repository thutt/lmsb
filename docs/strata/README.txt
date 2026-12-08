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


THE STRATA DOCUMENTS OF THE MANUALS
===================================

The files NAME.doc in this folder are the manuals of lmsb as Strata documents
(the format of the word processor Strata).  They are made from the sources
in docs/manual (the .src files) by scripts/docgen/mkmanual.py and are not
edited by hand.  The names are the kind and the name of the source: prog-NAME
for the program, mac-NAME for a macro module, lang-NAME for a language, and
index for the index of the manuals.  The order and the numbers are in
docs/manual/master.txt.

To make them again after a source changes, run scripts/keep-docs and commit
the result.  "lmsb-build verify" fails while the documents are out of date
(tests/check_strata_docs.py).  The PDF files are made only at a release, from
these documents, with the Printer of Strata ("lmsb-build docs" in the steps
of docs/RELEASE-MODEL.txt); they are attached to the release and are not kept
in the repository.
