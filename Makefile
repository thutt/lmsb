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

# The makefile of lmsb.  The build directory and the build type come from the
# environment which
#
#     source scripts/setup [-b debug|release|asan|tsan|msan] /tmp/lmsb-build
#
# prepares.  Everything a build makes goes to the build directory, which is
# outside the source tree.  Nothing is ever written into the source tree.
#
# The default target builds everything.  "make help" lists the targets.  The
# normal way to build is the script scripts/lmsb-build.

SRCROOT := $(abspath $(CURDIR))
PROJECT := $(abspath $(CURDIR)/..)

# Only "help" works without a build directory.
ifneq ($(MAKECMDGOALS),help)
ifeq ($(LMSB_BUILD_DIR),)
$(error LMSB_BUILD_DIR is not set.  Run: source scripts/setup /tmp/lmsb-build)
endif
O := $(abspath $(LMSB_BUILD_DIR))
ifneq ($(filter $(PROJECT)/%,$(O)/),)
$(error refusing to build inside the source tree \
        ($(O) is inside $(PROJECT)); use scripts/setup)
endif
endif

LMSB_BUILD_TYPE ?= debug
# The default prefix depends on who installs: root installs for the system
# under /usr/local, and any other user installs under the home folder.  The
# prefix can still be given on the command line.
ifeq ($(shell id -u),0)
PREFIX ?= /usr/local
else
PREFIX ?= $(HOME)/.local
endif
CC ?= cc
CC_IS_CLANG := $(shell $(CC) --version 2>/dev/null | grep -c clang)

# The hardening of every build type: stack protectors, no common symbols, and
# a position independent program with a read-only relocation table and no lazy
# binding (tests/check_hardening.py looks at the result).  The release type
# also checks the calls of the C library which write into a buffer; that needs
# an optimizing compiler, so the other types do not have it, and the compiler
# of some systems defines the macro already, so it is undefined first.
HARDEN_COMPILE := -fstack-protector-strong -fno-common -fPIE
HARDEN_LINK := -pie -Wl,-z,relro,-z,now

ifeq ($(LMSB_BUILD_TYPE),debug)
TYPE_FLAGS := -O0 -g -DLMSB_DEBUG
else ifeq ($(LMSB_BUILD_TYPE),release)
TYPE_FLAGS := -O2 -DLMSB_RELEASE -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=2
else ifeq ($(LMSB_BUILD_TYPE),asan)
TYPE_FLAGS := -O1 -g -fno-omit-frame-pointer \
	-fsanitize=address,undefined -DLMSB_ASAN
else ifeq ($(LMSB_BUILD_TYPE),tsan)
TYPE_FLAGS := -O1 -g -fno-omit-frame-pointer -fsanitize=thread -DLMSB_TSAN
else ifeq ($(LMSB_BUILD_TYPE),msan)
# The memory sanitizer is a feature of clang; gcc has none.
ifeq ($(CC_IS_CLANG),0)
$(error the build type msan needs clang (the memory sanitizer is not in gcc); \
        use: CC=clang source scripts/setup -b msan DIR)
endif
TYPE_FLAGS := -O1 -g -fno-omit-frame-pointer -fsanitize=memory \
	-fsanitize-memory-track-origins -DLMSB_MSAN
else
$(error LMSB_BUILD_TYPE must be debug, release, asan, tsan or msan, not \
        $(LMSB_BUILD_TYPE))
endif

PACKAGES := x11 xft fontconfig
# The warnings of the compiler, all of them errors.  The base group is the one
# which has always been on.  -Wconversion includes -Wsign-conversion in C.
WARNINGS_BASE := -Wall -Wextra -Wpedantic -Wshadow -Wconversion \
	-Wstrict-prototypes -Wmissing-prototypes \
	-Wformat=2 -Wcast-qual -Wwrite-strings -Wundef -Wredundant-decls \
	-Wold-style-definition -Wnested-externs -Wswitch-enum

# The options of gcc which were added in item B22, in groups.  Group 1 is the
# flow of control: tests and branches which repeat each other, a switch with
# no default, and a jump over the start of a variable.  -Wunreachable-code is
# accepted by gcc and does nothing in any version since 4.5; it stays so that
# the list is the one of the item.
WARNINGS_GCC_FLOW := -Wlogical-op -Wduplicated-cond -Wduplicated-branches \
	-Wswitch-default -Wjump-misses-init -Wunreachable-code

# Group 2 is data: alignment, the promotion of floats, the comparison of
# floats, the cast of the result of a function, and what the optimizer can
# prove about overflow, aliasing and null pointers.
WARNINGS_GCC_DATA := -Wcast-align -Wdouble-promotion -Wfloat-equal \
	-Wbad-function-cast -Wstrict-overflow=2 -Wstrict-aliasing=2 \
	-Wnull-dereference

# Group 3 is the text of formats and the declarations: the signs of the
# arguments of a format, the size of the output, a function which is not
# static and has no prototype, and a macro which is never used.
WARNINGS_GCC_TEXT := -Wformat-signedness -Wformat-overflow=2 \
	-Wformat-truncation=1 -Wmissing-declarations -Wunused-macros

# Group 4 is the hazards: arrays and stack memory of a size which is not
# known, nested functions which need an executable stack, packed structures,
# and features of newer C standards.
WARNINGS_GCC_HAZARD := -Wvla -Walloca -Wtrampolines -Wpacked \
	-Wc99-c11-compat

# Options of item B22 which are NOT used, with the reason:
#   -Wformat-truncation=2   Level 2 warns for every %s directive whose
#                           argument is a string of unknown length written to
#                           a fixed buffer, and a path buffer is never large
#                           enough for the longest string the type allows
#                           (about 300 reports for the code which already
#                           checks the result of snprintf).  Level 1, which
#                           -Wall includes, finds the real cases.

# clang: -Weverything, less the options which fight the style of the code or
# have no meaning for C99 code.  The gcc groups above do not apply to it, as
# -Weverything has the matching options.
#   -Wno-unsafe-buffer-usage      Every use of a pointer with an index or an
#                                 addition is reported (thousands); that is
#                                 how C is written.
#   -Wno-padded                   Reports the layout of every structure.
#   -Wno-covered-switch-default   The opposite of -Wswitch-default, which the
#                                 gcc build has on.
#   -Wno-declaration-after-statement  C99 allows declarations anywhere.
#   -Wno-disabled-macro-expansion, -Wno-reserved-macro-identifier  Macros of
#                                 the C library and the feature macros which
#                                 the system headers need.
#   -Wno-missing-noreturn         C99 has no way to say noreturn.
#   -Wno-format-nonliteral        The functions which pass a format and a
#                                 va_list on to vsnprintf.
#   -Wno-unreachable-code         The build type is a constant of the
#                                 program (src/buildtype.h): code for the
#                                 other types is compiled, then removed.
#   -Wno-used-but-marked-unused   The checked functions of the C library of
#                                 the release type (_FORTIFY_SOURCE) are
#                                 marked unused in the headers.
WARNINGS_CLANG := -Weverything -Wno-unsafe-buffer-usage -Wno-padded \
	-Wno-covered-switch-default \
	-Wno-declaration-after-statement -Wno-disabled-macro-expansion \
	-Wno-reserved-macro-identifier -Wno-missing-noreturn \
	-Wno-format-nonliteral -Wno-unreachable-code \
	-Wno-used-but-marked-unused

ifeq ($(CC_IS_CLANG),0)
WARNINGS_COMPILER := $(WARNINGS_GCC_FLOW) $(WARNINGS_GCC_DATA) \
	$(WARNINGS_GCC_TEXT) $(WARNINGS_GCC_HAZARD)
else
WARNINGS_COMPILER := $(WARNINGS_CLANG)
endif
# The major version of clang comes from the caller (scripts/lmsb-build sets
# CLANG_MAJOR from clang --version); it is empty for the other compilers.
# Clang 21 adds -Wimplicit-void-ptr-cast to -Weverything, as a C++
# compatibility warning, and -Werror makes it fail the build.  Clang 19 does
# not know that option, so the option is given only for clang 21.  Item C220
# in worklist.txt standardizes on one clang version, which removes this test.
CLANG_MAJOR ?=
CLANG21_WARNINGS := -Wno-implicit-void-ptr-cast
WARNINGS_CLANG_VERSION := $(if $(filter 21,$(CLANG_MAJOR)),$(CLANG21_WARNINGS))
WARNINGS := $(WARNINGS_BASE) $(WARNINGS_COMPILER) $(WARNINGS_CLANG_VERSION) \
	-Werror
CFLAGS_ALL = -std=c99 $(TYPE_FLAGS) $(HARDEN_COMPILE) $(WARNINGS) -MMD -Isrc \
	-I$(O) \
	-DLMSB_MACROS_SOURCE='"$(SRCROOT)/macros"' \
	$(shell pkg-config --cflags $(PACKAGES))
LIBS := $(shell pkg-config --libs $(PACKAGES))
LDFLAGS_ALL = $(TYPE_FLAGS) $(HARDEN_LINK)

VPATH := src:tests
OBJ = $(O)/obj
PROGRAM_OBJECTS = main args charwidth screen boxdraw ctldraw keynames buffer \
	cursor xfront \
	files prompt editor macro_lex macro_parse macro_check macro_vm macro_value \
	macro_lib macro_edit macro_files \
	macro_system \
	macro_core macro_events macro_timers macro_layers macro_jobs macro_socket macro_askpass macro_filehandler macro_maps macro_json macro_strings macro_bulk \
	macro_dir \
	config \
	state \
	statedir \
	colors \
	x11colors \
	fontface \
	colordraw \
	damage \
	rolepick \
	macro_colors2 \
	macro_config \
	jobs \
	macro_build \
	layer \
	menu \
	dialog \
	macro_dialog \
	marks \
	scrap \
	undo \
	macro_marks \
	lang \
	lang_forms \
	lang_edit \
	langreg \
	macro_lang \
	keytable \
	keystroke \
	macro_keys \
	bufferlist \
	window \
	windraw \
	scrollbar \
	highlight \
	macro_highlight \
	statusrow \
	matchmark \
	macro_windows \
	macro_bufnum \
	filebuf \
	pty \
	term \
	termkeys \
	termwin \
	macro_term \
	filewatch \
	dircache \
	remname \
	askpass \
	askdialog \
	pattern \
	search \
	macro_search \
	macro_text \
	complete \
	macro_path \
	macro_ui \
	mouse \
	mouse_text \
	macro_mouse \
	idle \
	macro_routines \
	session_prims
TESTS = test_screen test_keynames test_boxdraw test_buffer test_cursor \
	test_macro test_macro_core test_args test_files \
	test_macro_files test_prompt test_editor \
	test_config \
	test_state \
	test_statedir \
	test_colors \
	test_colorattr \
	test_damage \
	test_ctldraw \
	test_syntaxcolors \
	test_colorcmd \
	test_windowcolor \
	test_autosave_macro \
	test_macro_config \
	test_jobs \
	test_errors \
	test_macro_build \
	test_layer \
	test_menu \
	test_dialog \
	test_macro_dialog \
	test_complete \
	test_picklist \
	test_macro_path \
	test_dircache \
	test_path \
	test_marks \
	test_scrap \
	test_undo \
	test_macro_marks \
	test_reference \
	test_lang \
	test_langreg \
	test_langclasses \
	test_startup \
	test_reindent test_reformat \
	test_reformat_edges \
	test_keys_edges \
	test_comment_edges \
	test_phpps \
	test_indent \
	test_indentparams \
	test_brace \
	test_conv \
	test_keytable \
	test_keystroke \
	test_macro_keys \
	test_bufferlist \
	test_window \
	test_windraw \
	test_highlight \
	test_statusrow \
	test_matchmark \
	test_macro_windows \
	test_probe_dialog \
	test_probe_commands \
	test_ide \
	test_bufnum \
	test_mailserver \
	test_askpass \
	test_askdialog \
	test_askdialog_describe \
	test_sshd \
	test_remdir \
	test_remstand \
	test_url \
	test_mail \
	test_mailmbox \
	test_pattern \
	test_search \
	test_macro_search \
	test_macro_wp \
	test_macro_ui \
	test_filetabs \
	test_term \
	test_pty \
	test_termwin \
	test_filewatch \
	test_macro_term \
	test_margins \
	test_words \
	test_readonly \
	test_dired \
	test_scrollbar \
	test_mouse \
	test_session \
	test_session_prims \
	test_routine_scan \
	test_help \
	test_macro_help \
	test_guide \
	test_manual \
	test_layout \
	test_idle \
	test_routines_all

# The macro files and their data (the languages, the color schemes, the key
# tables, the help topics and the tables of the build tools) go to the
# directory macros of the build directory, in the same tree as in the source.
# They are found by wildcard, so that a new file needs no new rule.
MACRO_SOURCES := $(wildcard \
	macros/*.cb macros/*.txt \
	macros/lang/*.lang macros/lang/*.routines \
	macros/schemes/*.scheme \
	macros/keytables/*.keys macros/keytables/*.help \
	macros/tools/*.fmt macros/tools/*.txt \
	macros/help/*.hlp macros/help/*.txt)
MANUAL_TEXT_FILES = $(O)/macros/help/manual-index.hlp \
	$(O)/macros/help/manual-program.hlp \
	$(O)/macros/help/manual-macros.hlp \
	$(O)/macros/help/manual-languages.hlp
MACRO_FILES = $(MACRO_SOURCES:%=$(O)/%) $(O)/macros/help/generated.hlp \
	$(MANUAL_TEXT_FILES)

# Where an older build put the same files: beside the program.  A build
# directory which was used before is cleaned of them.
OLD_MACRO_FILES = $(MACRO_SOURCES:macros/%=$(O)/%) $(O)/help/generated.hlp \
	$(MANUAL_TEXT_FILES:$(O)/macros/%=$(O)/%)
OLD_MACRO_DIRS = $(O)/lang $(O)/schemes $(O)/keytables $(O)/tools $(O)/help
REMOVE_OLD_MACROS = rm -f $(OLD_MACRO_FILES); \
	for d in $(OLD_MACRO_DIRS); do \
		if [ -d $$d ]; then rmdir --ignore-fail-on-non-empty $$d; fi; \
	done

.PHONY: all test help clean analyze macro-files docs install install-docs \
	uninstall

# Keep the objects of the tests, so that a second run is fast.
.SECONDARY:

all: $(O)/lmsb $(O)/lmsbcb $(O)/lmsb-askpass macro-files

# The manuals (worklist C117): a Strata document and a PDF file of every
# source of docs/manual.  This is a target of its own and is not part of "all":
# the PDF files are made by the Printer of Strata, so strprint must be in the
# PATH (Strata must be installed).  The sources and the generator are the
# prerequisites, so that a change of one of them makes the manuals again.
MANUAL_SOURCES := $(sort $(wildcard docs/manual/program/*.src \
	docs/manual/macros/*.src docs/manual/languages/*.src \
	docs/manual/index.src))
MANUAL_TOOLS := scripts/mkdocs scripts/docgen/mkmanual.py

docs: $(O)/docs/docs.stamp

$(O)/docs/docs.stamp: $(MANUAL_SOURCES) $(MANUAL_TOOLS)
	@mkdir -p $(@D)
	scripts/mkdocs
	@touch $@

# The install system (not there yet) takes the files that docs.list names, in
# the folder docs of the build directory, to PREFIX/share/lmsb/.
install-docs: docs
	@case "$$(id -u)" in 0) ;; *) \
	    [ -n "$(DESTDIR)" ] || case "$(PREFIX)" in "$(HOME)"/*) ;; \
	    *) echo "install-docs: a user who is not root installs under" \
	        "$(HOME) only; PREFIX is $(PREFIX)" >&2; exit 1;; \
	    esac;; \
	esac
	@mkdir -p $(DESTDIR)$(PREFIX)/share/lmsb/doc \
		$(DESTDIR)$(PREFIX)/share/lmsb/pdf
	@for f in `cat $(O)/docs/docs.list`; do \
		d=$${f%%/*}; \
		cp $(O)/docs/$$f $(DESTDIR)$(PREFIX)/share/lmsb/$$d/; \
	done

# The install of the program (worklist C225).  The programs go to PREFIX/bin
# and the macro files to PREFIX/share/lmsb/macros, where the program finds
# them beside its own folder (src/editor.c, macro_dirs).  The build type of
# the install is the release type: the debug type writes to the terminal.
install: all
	@case "$$(id -u)" in 0) ;; *) \
	    [ -n "$(DESTDIR)" ] || case "$(PREFIX)" in "$(HOME)"/*) ;; \
	    *) echo "install: a user who is not root installs under" \
	        "$(HOME) only; PREFIX is $(PREFIX)" >&2; exit 1;; \
	    esac;; \
	esac
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/lmsb/macros
	install -m 755 $(O)/lmsb $(O)/lmsbcb $(O)/lmsb-askpass \
		$(DESTDIR)$(PREFIX)/bin/
	cp -R $(O)/macros/. $(DESTDIR)$(PREFIX)/share/lmsb/macros/

# The removal of what install and install-docs copied (worklist C230).  The
# files are taken from the build directory, so the same build directory and
# PREFIX must be given as at the install.  Only those files are removed,
# and the folders which become empty; no folder is removed by force.
uninstall:
	for f in lmsb lmsbcb lmsb-askpass; do \
		rm -f $(DESTDIR)$(PREFIX)/bin/$$f; \
	done
	find $(O)/macros -type f -printf '%P\n' | while read f; do \
		rm -f "$(DESTDIR)$(PREFIX)/share/lmsb/macros/$$f"; \
	done
	if [ -f $(O)/docs/docs.list ]; then \
		for f in `cat $(O)/docs/docs.list`; do \
			rm -f $(DESTDIR)$(PREFIX)/share/lmsb/$$f; \
		done; \
	fi
	find $(DESTDIR)$(PREFIX)/share/lmsb -depth -type d \
		-exec rmdir {} \; 2> /dev/null || true

macro-files: $(MACRO_FILES)
	@$(REMOVE_OLD_MACROS)

$(MACRO_SOURCES:%=$(O)/%): $(O)/%: %
	@mkdir -p $(@D)
	cp $< $@

# One of the help topics is made from the manuals at build time
# (scripts/mkhelp.py).
$(O)/macros/help/generated.hlp: scripts/mkhelp.py docs/MACRO-REFERENCE.txt \
	docs/PROGRAM-REFERENCE.txt macros/keytables/default.help
	@mkdir -p $(@D)
	python3 -I -B scripts/mkhelp.py docs/MACRO-REFERENCE.txt \
		docs/PROGRAM-REFERENCE.txt macros/keytables/default.help $@

# The manuals in the text form of the help system (worklist C173) are made
# from the same sources as the Strata documents, by scripts/docgen/mktext.py,
# and are installed with the macros.  They are not kept in the repository.
$(O)/macros/help/manual-program.hlp: scripts/docgen/mktext.py \
	scripts/docgen/mkmanual.py docs/manual/master.txt \
	$(sort $(wildcard docs/manual/program/*.src docs/manual/macros/*.src \
	docs/manual/languages/*.src docs/manual/index.src))
	@mkdir -p $(@D)
	python3 -I -B scripts/docgen/mktext.py docs/manual $(@D)

# The program makes all four files at once; the others wait for the first.
$(filter-out $(O)/macros/help/manual-program.hlp,$(MANUAL_TEXT_FILES)): \
	$(O)/macros/help/manual-program.hlp
	@test -f $@

$(O)/lmsb: $(PROGRAM_OBJECTS:%=$(OBJ)/%.o)
	$(CC) $(LDFLAGS_ALL) -o $@ $^ $(LIBS)

# The version of the program (scripts/lmsb-version, or LMSB_VERSION when it
# is set).  The header is written only when its text changes, so that the
# objects which include it are not built again without a change.
LMSB_VERSION ?= $(shell $(SRCROOT)/scripts/lmsb-version)
$(O)/version.h: FORCE
	@mkdir -p $(O)
	@printf '#define LMSB_VERSION "%s"\n' '$(LMSB_VERSION)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

.PHONY: FORCE
FORCE:

$(OBJ)/main.o: $(O)/version.h

$(OBJ)/%.o: %.c
	@mkdir -p $(OBJ)
	$(CC) $(CFLAGS_ALL) -c -o $@ $<

# The unit tests need no display.  Each is a program which exits with a
# status that is not zero when a check fails.
CORE_OBJECTS = args charwidth screen keynames boxdraw ctldraw buffer cursor \
	macro_lex \
	macro_parse macro_check macro_vm macro_value macro_lib macro_edit macro_files files \
	macro_system \
	macro_core macro_events macro_timers macro_layers macro_jobs macro_socket macro_askpass macro_filehandler macro_maps macro_json macro_strings macro_bulk \
	macro_dir \
	prompt editor \
	config \
	state \
	statedir \
	colors \
	x11colors \
	fontface \
	colordraw \
	damage \
	rolepick \
	macro_colors2 \
	macro_config \
	jobs \
	macro_build \
	layer \
	menu \
	dialog \
	macro_dialog \
	marks \
	scrap \
	undo \
	macro_marks \
	lang \
	lang_forms \
	lang_edit \
	langreg \
	macro_lang \
	keytable \
	keystroke \
	macro_keys \
	bufferlist \
	window \
	windraw \
	scrollbar \
	highlight \
	macro_highlight \
	statusrow \
	matchmark \
	macro_windows \
	macro_bufnum \
	filebuf \
	pty \
	term \
	termkeys \
	termwin \
	macro_term \
	filewatch \
	dircache \
	remname \
	askpass \
	askdialog \
	pattern \
	search \
	macro_search \
	macro_text \
	complete \
	macro_path \
	macro_ui \
	mouse \
	mouse_text \
	macro_mouse \
	idle \
	macro_routines \
	session_prims

$(O)/tests/%: $(OBJ)/%.o $(CORE_OBJECTS:%=$(OBJ)/%.o)
	@mkdir -p $(O)/tests
	$(CC) $(LDFLAGS_ALL) -o $@ $^

# The program lmsb-askpass is run by ssh as its SSH_ASKPASS (item C167): it
# sends the question to the editor and prints the answer.  It needs nothing
# of the editor but the socket module, and its tests find it by the
# environment variable LMSB_ASKPASS_HELPER.
$(O)/lmsb-askpass: $(OBJ)/askpass_main.o $(OBJ)/askpass.o
	$(CC) $(LDFLAGS_ALL) -o $@ $^

$(O)/tests/test_askpass $(O)/tests/test_askdialog $(O)/tests/test_sshd \
	$(O)/tests/test_remdir $(O)/tests/test_remstand \
	$(O)/tests/test_macro_core: \
	| $(O)/lmsb-askpass

# The program lmsbcb is the macro compiler of lmsb; the command of the build for
# .cb files runs it.
$(O)/lmsbcb: $(OBJ)/lmsbcb.o $(CORE_OBJECTS:%=$(OBJ)/%.o)
	$(CC) $(LDFLAGS_ALL) -o $@ $^

# The test of the build runs lmsbcb.
$(O)/tests/test_macro_build: | $(O)/lmsbcb

# The test of the layout of the build looks at what a build made.
$(O)/tests/test_layout: | $(O)/lmsb $(O)/lmsbcb macro-files

# Each test program runs as a target of its own, so that make -j runs them at
# the same time.  The tests share nothing: each makes its own directory under
# TMPDIR.
RUN_TESTS = $(TESTS:%=run-%)

# No test reads or changes the data of the person who runs it: each has a
# home directory, a configuration and a state directory of its own
# (tests/check_isolation.py).
TEST_HOME = $(abspath $(O))/home/$*
TEST_ENV = env -u XDG_CONFIG_HOME -u XDG_STATE_HOME -u LMSB_MACRO_PATH \
	-u LMSB_ASKPASS_HELPER -u LMSB_SSH_CONFIG \
	LMSB_ASKPASS_HELPER=$(abspath $(O))/lmsb-askpass \
	HOME=$(TEST_HOME) LMSB_CONFIG=$(TEST_HOME)/config \
	LMSB_STATE_DIR=$(TEST_HOME)/state

.PHONY: $(RUN_TESTS)

$(RUN_TESTS): run-%: $(O)/tests/%
	@echo "running $*"
	@rm -rf $(TEST_HOME) && mkdir -p $(TEST_HOME)
	@$(TEST_ENV) $(O)/tests/$*

test: $(RUN_TESTS)
	@echo "all tests passed ($(LMSB_BUILD_TYPE))"

# The static analyzer of gcc (-fanalyzer) over the program and the code of the
# unit tests which it shares.  The analysis is not a build type, because it
# makes no program: each source file is compiled to nothing, with the analyzer
# on and its warnings as errors, and the file which passed is noted in the
# build directory.  The analyzer needs gcc 15 or newer (see below).  The
# reports which
# were examined and are not defects stay off for the file, each with its
# reason:
#   jobs     Out of bounds read: the analyzer loses the null pointer which
#            ends the vector of the shell (copy_vector counts to it).
#   macro_socket  Leak of a file descriptor: the descriptors of the sockets
#            are kept in the table of the core and closed by socket_close and
#            macro_sockets_free; the analyzer does not follow them through
#            the structure.
#   askpass  Leak of a file descriptor: the descriptor which listens is kept in
#            the structure of the questions and closed by askpass_stop; the
#            analyzer does not follow it through the structure (as for macro_socket).
#   macro_value  Leak of a copy of a string: the copy is stored through the
#            pointer of the caller, into memory which the analyzer takes to
#            have moved when the list is grown by realloc.
ANALYZE_SKIP_jobs := -Wno-analyzer-out-of-bounds
ANALYZE_SKIP_macro_socket := -Wno-analyzer-fd-leak
ANALYZE_SKIP_askpass := -Wno-analyzer-fd-leak
ANALYZE_SKIP_macro_value := -Wno-analyzer-malloc-leak
ANALYZE_SOURCES := $(sort $(PROGRAM_OBJECTS) $(CORE_OBJECTS) lmsbcb \
	askpass_main)

$(O)/analyze/%.ok: %.c | $(O)/version.h
	@mkdir -p $(O)/analyze
	$(CC) -std=c99 -O1 -fanalyzer -Werror -MMD -MF $(O)/analyze/$*.d \
		-Isrc -I$(O) -DLMSB_RELEASE \
		-DLMSB_MACROS_SOURCE='"$(SRCROOT)/macros"' \
		$(shell pkg-config --cflags $(PACKAGES)) \
		$(ANALYZE_SKIP_$*) -c -o /dev/null $<
	@touch $@

-include $(ANALYZE_SOURCES:%=$(O)/analyze/%.d)

# The analyzer of gcc 14 and older reports the string functions of this code
# (an out of bounds read of a string which a test has just made, a null
# argument which a test has just checked), so the check needs gcc 15 or newer.
CC_MAJOR := $(shell $(CC) -dumpversion 2>/dev/null | cut -d. -f1)
ANALYZER_USABLE := $(shell test "$(CC_IS_CLANG)" = 0 && \
	test "$(CC_MAJOR)" -ge 15 2>/dev/null && echo yes)
ifeq ($(ANALYZER_USABLE),yes)
analyze: $(ANALYZE_SOURCES:%=$(O)/analyze/%.ok)
	@echo "analyze: nothing reported"
else
analyze:
	@echo "analyze: skipped; it needs gcc 15 or newer ($(CC) is not)"
endif

help:
	@echo "all    Build lmsb in the build directory (the default)."
	@echo "test   Build and run the unit tests."
	@echo "analyze Run the static analyzer of gcc (-fanalyzer) over the sources."
	@echo "docs   Make the manuals: Strata documents and PDF files (not in"
	@echo "       all; strprint of Strata must be in the PATH)."
	@echo "install      Copy the programs and the macro files to PREFIX."
	@echo "install-docs Copy the documents and the PDF files to PREFIX."
	@echo "uninstall  Remove the files that install and install-docs copied."
	@echo "clean  Remove what the build made in the build directory."
	@echo "help   Show this list."
	@echo "Use scripts/lmsb-build; it also has verify and check-tools."

# The build directory holds only products, so these are all that is removed.
clean:
	rm -rf $(O)/obj $(O)/tests $(O)/lmsb $(O)/lmsbcb $(O)/lmsb-askpass \
		$(O)/macros \
		$(O)/docs
	@$(REMOVE_OLD_MACROS)

-include $(wildcard $(O)/obj/*.d)
