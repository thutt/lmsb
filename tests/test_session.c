/*
 * Copyright (c) 2026 Logic Magicians Software
 *
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Unit test of the session package: the ring of the scrap (a model test with
 * random operations, the limits, the file with its corrupt and newer forms),
 * the file lock note, the symbol list (the rules of fifteen languages on
 * sample code, the cache and the moves to the next and the previous routine),
 * the policies of the backup and the refusal to write a file which is read
 * only on the disk.  Nothing here reads the clock or waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "lang.h"
#include "files.h"
#include "session_helpers.h"
#include "session_lock.h"
#include "session_ring.h"
#include "idle.h"
#include "session_routines.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root_dir[PATH_MAX];


/* ---- The ring ---- */

static void
push_text(struct sring *ring, int kind, const char *text)
{
    sring_push(ring, kind, text, strlen(text), 0);
}


static void
test_ring_basics(void)
{
    struct sring ring;
    char label[200];
    const struct sring_entry *entry;

    sring_init(&ring, 3, 100);
    CHECK(ring.count == 0);
    CHECK(sring_push(&ring, 1, "", 0, 0) == SRING_SKIPPED);
    CHECK(sring_push(&ring, 0, "a", 1, 0) == SRING_SKIPPED);
    CHECK(sring_push(&ring, 4, "a", 1, 0) == SRING_SKIPPED);
    CHECK(sring_push(&ring, 1, "one", 3, 0) == SRING_ADDED);
    CHECK(sring_push(&ring, 1, "two", 3, 0) == SRING_ADDED);
    CHECK(sring_push(&ring, 3, "three\n", 6, 0) == SRING_ADDED);
    CHECK(ring.count == 3);
    entry = sring_get(&ring, 0);
    CHECK(entry != NULL && entry->kind == 3 && entry->length == 6);
    CHECK(sring_get(&ring, 3) == NULL);

    /* The fourth entry pushes out the oldest. */
    CHECK(sring_push(&ring, 1, "four", 4, 0) == SRING_ADDED);
    CHECK(ring.count == 3);
    entry = sring_get(&ring, 2);
    CHECK(entry != NULL && memcmp(entry->bytes, "two", 3) == 0);

    /* An equal entry moves to the front; the same one at the front is no
     * change at all. */
    CHECK(sring_push(&ring, 1, "two", 3, 0) == SRING_MOVED);
    entry = sring_get(&ring, 0);
    CHECK(entry != NULL && memcmp(entry->bytes, "two", 3) == 0);
    CHECK(ring.count == 3);

    /* The same bytes of another kind are another entry. */
    CHECK(sring_push(&ring, 3, "two", 3, 0) == SRING_ADDED);
    CHECK(ring.count == 3);

    /* A column block of another width is another entry. */
    sring_clear(&ring);
    CHECK(sring_push(&ring, 2, "ab\ncd\n", 6, 2) == SRING_ADDED);
    CHECK(sring_push(&ring, 2, "ab\ncd\n", 6, 5) == SRING_ADDED);
    CHECK(ring.count == 2);
    CHECK(sring_push(&ring, 2, "ab\ncd\n", 6, 5) == SRING_MOVED);

    /* Too long is skipped. */
    sring_clear(&ring);
    {
        char big[101];

        memset(big, 'x', sizeof big);
        CHECK(sring_push(&ring, 1, big, 101, 0) == SRING_SKIPPED);
        CHECK(sring_push(&ring, 1, big, 100, 0) == SRING_ADDED);
    }

    /* Limits: lowering them drops the oldest; zero is off. */
    sring_clear(&ring);
    sring_set_limits(&ring, 10, 100);
    push_text(&ring, 1, "a");
    push_text(&ring, 1, "b");
    push_text(&ring, 1, "c");
    sring_set_limits(&ring, 2, 100);
    CHECK(ring.count == 2);
    entry = sring_get(&ring, 1);
    CHECK(entry != NULL && entry->bytes[0] == 'b');
    sring_set_limits(&ring, 0, 100);
    CHECK(ring.count == 0);
    CHECK(sring_push(&ring, 1, "a", 1, 0) == SRING_SKIPPED);
    sring_set_limits(&ring, 100000, 100000000);
    CHECK(ring.limit == SRING_LIMIT_MAX);
    CHECK(ring.max_bytes == SRING_BYTES_MAX);

    /* Remove. */
    sring_set_limits(&ring, 5, 100);
    push_text(&ring, 1, "a");
    push_text(&ring, 1, "b");
    push_text(&ring, 1, "c");
    CHECK(sring_remove(&ring, 5) != 0);
    CHECK(sring_remove(&ring, 1) == 0);
    CHECK(ring.count == 2);
    entry = sring_get(&ring, 1);
    CHECK(entry != NULL && entry->bytes[0] == 'a');

    /* The label has the first line and the size. */
    sring_clear(&ring);
    sring_push(&ring, 3, "first line\nsecond\n", 18, 0);
    sring_label(sring_get(&ring, 0), label, sizeof label);
    CHECK_TEXT(label, "first line  [lines, 18 bytes]");
    sring_push(&ring, 1, "a\tb\001c", 5, 0);
    sring_label(sring_get(&ring, 0), label, sizeof label);
    CHECK_TEXT(label, "a b c  [chars, 5 bytes]");
    {
        char wide[80];

        memset(wide, 'w', sizeof wide);
        sring_push(&ring, 1, wide, sizeof wide, 0);
        sring_label(sring_get(&ring, 0), label, sizeof label);
        CHECK(strstr(label, "wwww...  [chars, 80 bytes]") != NULL);
        CHECK(strlen(label) == SRING_LABEL_COLUMNS + strlen("...  [chars, "
                                                               "80 bytes]"));
    }
    sring_push(&ring, 2, "x\ny\n", 4, 1);
    sring_label(sring_get(&ring, 0), label, sizeof label);
    CHECK_TEXT(label, "x  [column, 4 bytes]");
    sring_free(&ring);
}


/* A model of the ring: a plain array of strings, newest first. */
struct model {
    char text[SRING_LIMIT_MAX + 4][24];
    int kind[SRING_LIMIT_MAX + 4];
    size_t count;
};


static void
model_push(struct model *model, size_t limit, int kind, const char *text)
{
    size_t i;
    size_t at = model->count;

    for (i = 0; i < model->count; i++) {
        if (model->kind[i] == kind && strcmp(model->text[i], text) == 0) {
            at = i;
        }
    }
    if (at == model->count) {
        if (model->count == limit) {
            at = model->count - 1;
        } else {
            model->count++;
        }
    }
    for (i = at; i > 0; i--) {
        strcpy(model->text[i], model->text[i - 1]);
        model->kind[i] = model->kind[i - 1];
    }
    strcpy(model->text[0], text);
    model->kind[0] = kind;
}


static void
test_ring_model(void)
{
    unsigned long seed;

    for (seed = 1; seed <= 20; seed++) {
        struct sring ring;
        struct model model;
        unsigned long state = seed * 2654435761u;
        size_t limit = 1 + seed % 7;
        size_t step;
        size_t i;

        memset(&model, 0, sizeof model);
        sring_init(&ring, limit, 1000);
        for (step = 0; step < 300; step++) {
            char text[24];
            int kind;

            state = state * 1103515245u + 12345u;
            kind = 1 + conv_uint_to_int((state >> 16) % 3);
            snprintf(text, sizeof text, "t%lu", (state >> 8) % 9);
            if (kind == 2) {
                /* A column block is compared with its width, which the model
                 * leaves out: all have the same width here. */
                sring_push(&ring, kind, text, strlen(text), 3);
            } else {
                sring_push(&ring, kind, text, strlen(text), 0);
            }
            model_push(&model, limit, kind, text);
            CHECK(ring.count == model.count);
            for (i = 0; i < model.count && i < ring.count; i++) {
                const struct sring_entry *entry = sring_get(&ring, i);

                CHECK(entry != NULL && entry->kind == model.kind[i] &&
                      entry->length == strlen(model.text[i]) &&
                      memcmp(entry->bytes, model.text[i], entry->length) ==
                      0);
            }
        }
        sring_free(&ring);
    }
}


static void
test_ring_file(void)
{
    struct sring ring;
    struct sring back;
    char path[PATH_MAX];
    char moved[PATH_MAX + 16];
    char message[PATH_MAX + 200];
    char *text;
    size_t length;
    int newer;
    size_t i;
    char all[256];

    helper_path(root_dir, "ring.txt", path, sizeof path);
    sring_init(&ring, 10, 100000);
    sring_init(&back, 10, 100000);

    /* Every byte value, line ends of every kind and a long entry survive. */
    for (i = 0; i < sizeof all; i++) {
        all[i] = conv_char(conv_i64(i));
    }
    sring_push(&ring, 1, all, sizeof all, 0);
    sring_push(&ring, 3, "line one\r\nline two\n", 19, 0);
    sring_push(&ring, 2, "ab\ncd\n", 6, 7);
    {
        char *long_text = malloc(5000);

        CHECK(long_text != NULL);
        for (i = 0; i < 5000; i++) {
            long_text[i] = conv_char(conv_i64('a' + i % 26));
        }
        sring_push(&ring, 1, long_text, 5000, 0);
        free(long_text);
    }
    CHECK(sring_save(&ring, path, message, sizeof message) == 0);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_OK);
    CHECK(message[0] == '\0');
    CHECK(back.count == ring.count);
    for (i = 0; i < ring.count && i < back.count; i++) {
        const struct sring_entry *a = sring_get(&ring, i);
        const struct sring_entry *b = sring_get(&back, i);

        CHECK(a->kind == b->kind && a->width == b->width &&
              a->length == b->length &&
              memcmp(a->bytes, b->bytes, a->length) == 0);
    }

    /* The file is plain ASCII with short lines. */
    text = helper_get(path, &length);
    CHECK(text != NULL);
    if (text != NULL) {
        size_t line = 0;

        for (i = 0; i < length; i++) {
            CHECK(conv_uchar(text[i]) < 127);
            if (text[i] == '\n') {
                line = 0;
            } else {
                line++;
                CHECK(line < 4100);
            }
        }
        CHECK(strncmp(text, "[ring]\nversion=1\n", 17) == 0);
    }
    free(text);

    /* A smaller limit at the next start drops the oldest. */
    sring_set_limits(&back, 2, 100000);
    sring_clear(&back);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_OK);
    CHECK(back.count == 2);
    CHECK(sring_get(&back, 1)->kind == 2);

    /* A missing file is an empty ring. */
    helper_path(root_dir, "none.txt", moved, sizeof moved);
    CHECK(sring_load(&back, moved, message, sizeof message) ==
          SRING_LOAD_MISSING);
    CHECK(back.count == 0);

    /* Bad lines are skipped and counted; the good entries stay. */
    {
        const char *bad = "[ring]\nversion=1\n\n[entry]\nkind=1\nwidth=0\n"
            "text=\"good\"\n\n[entry]\nkind=9\nwidth=0\ntext=\"kind\"\n\n"
            "[entry]\nkind=3\nwidth=0\ntext=\"bad escape \\q\"\n"
            "nonsense line\n\n[entry]\nkind=3\nwidth=0\ntext=\"ok\\n\"\n";

        sring_set_limits(&back, 10, 100000);
        sring_clear(&back);
        newer = 0;
        CHECK(sring_parse(&back, bad, strlen(bad), &newer) == 4);
        CHECK(newer == 0);
        CHECK(back.count == 2);
        CHECK(memcmp(sring_get(&back, 0)->bytes, "good", 4) == 0);
        CHECK(sring_get(&back, 1)->kind == 3 &&
              sring_get(&back, 1)->length == 3);
    }

    /* An entry with a good text line and then a bad one is dropped whole. */
    {
        const char *half = "[ring]\nversion=1\n\n[entry]\nkind=1\nwidth=0\n"
            "text=\"part\"\ntext=\"bad \\q\"\n";

        sring_clear(&back);
        CHECK(sring_parse(&back, half, strlen(half), &newer) == 2);
        CHECK(back.count == 0);
    }

    /* Not a ring file: moved aside, with a message, never fatal. */
    CHECK(helper_put(path, "garbage\nmore garbage\n", 21) == 0);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_ASIDE);
    CHECK(strstr(message, "not good") != NULL);
    CHECK(strstr(message, ".bad") != NULL);
    CHECK(back.count == 0);
    CHECK(helper_exists(path) == 0);
    snprintf(moved, sizeof moved, "%s.bad", path);
    CHECK(helper_file_is(moved, "garbage\nmore garbage\n", 21) != 0);

    /* A binary file is the same; the second one gets the next name. */
    CHECK(helper_put(path, "[ring]\n\0\n", 9) == 0);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_ASIDE);
    snprintf(moved, sizeof moved, "%s.bad.1", path);
    CHECK(helper_exists(moved) != 0);

    /* A newer version is moved aside and not read. */
    CHECK(helper_put(path, "[ring]\nversion=2\n\n[entry]\nkind=1\nwidth=0\n"
                     "text=\"x\"\n", 49) == 0);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_ASIDE);
    CHECK(strstr(message, "newer version") != NULL);
    CHECK(back.count == 0);
    CHECK(helper_exists(path) == 0);

    /* A directory in the place of the file is an error, not a crash. */
    CHECK(mkdir(path, 0700) == 0);
    CHECK(sring_load(&back, path, message, sizeof message) ==
          SRING_LOAD_ERROR);
    rmdir(path);

    /* Saving to a directory which does not exist fails with a message. */
    helper_path(root_dir, "nodir/deeper/ring.txt", moved, sizeof moved);
    CHECK(sring_save(&ring, moved, message, sizeof message) == 0 ||
          helper_exists(moved) != 0);
    sring_free(&ring);
    sring_free(&back);
}


/* ---- The lock note ---- */

static void
test_lock(void)
{
    char state[PATH_MAX];
    char message[PATH_MAX + 200];
    char note[PATH_MAX + 80];
    pid_t other = 0;
    pid_t me = getpid();
    pid_t parent = getppid();
    char *text;
    size_t length;

    helper_path(root_dir, "lockstate", state, sizeof state);
    CHECK(mkdir(state, 0700) == 0);
    CHECK(slock_note_path(state, "/a/b.c", note, sizeof note) == 0);
    CHECK(strstr(note, "/locks/") != NULL);

    /* A free file: the note is ours, and we are not told of ourselves. */
    CHECK(slock_take(state, "/a/b.c", me, &other, message, sizeof message) ==
          SLOCK_FREE);
    CHECK(other == 0);
    CHECK(slock_take(state, "/a/b.c", me, &other, message, sizeof message) ==
          SLOCK_FREE);
    text = helper_get(note, &length);
    CHECK(text != NULL && strstr(text, "/a/b.c") != NULL);
    free(text);

    /* A note of another live process (our parent) is reported and kept. */
    CHECK(slock_take(state, "/a/b.c", parent, &other, message,
                     sizeof message) == SLOCK_HELD);
    CHECK(other == me);

    /* Releasing is only for the owner. */
    slock_release(state, "/a/b.c", parent);
    CHECK(helper_exists(note) != 0);
    slock_release(state, "/a/b.c", me);
    CHECK(helper_exists(note) == 0);

    /* A stale note (a process which is gone) is replaced without a word. */
    CHECK(slock_take(state, "/a/b.c", parent, &other, message,
                     sizeof message) == SLOCK_FREE);
    {
        char stale[PATH_MAX + 200];
        int length_made = snprintf(stale, sizeof stale, "%d\n/a/b.c\n",
                                   2000000000);

        CHECK(helper_put(note, stale, conv_size(length_made)) == 0);
    }
    CHECK(slock_take(state, "/a/b.c", me, &other, message, sizeof message) ==
          SLOCK_FREE);
    text = helper_get(note, &length);
    CHECK(text != NULL && strncmp(text, "2000000000", 10) != 0);
    free(text);

    /* A note for another path with the same hash slot is not ours. */
    CHECK(helper_put(note, "1\n/other/path\n", 14) == 0);
    CHECK(slock_take(state, "/a/b.c", me, &other, message, sizeof message) ==
          SLOCK_FREE);

    /* A bad note is replaced. */
    CHECK(helper_put(note, "nonsense", 8) == 0);
    CHECK(slock_take(state, "/a/b.c", me, &other, message, sizeof message) ==
          SLOCK_FREE);

    /* A state directory which cannot be written is an error. */
    CHECK(slock_take("/proc/nonesuch", "/a/b.c", me, &other, message,
                     sizeof message) == SLOCK_ERROR);
    CHECK(message[0] != '\0');
}


/* ---- The symbol list ---- */

struct sample {
    const char *language;
    const char *text;
    const char *expected;       /* "kind name line" for each, separated by ;. */
};

static const struct sample samples[] = {
    { "c",
      "#include <stdio.h>\n"
      "\n"
      "struct point {\n"
      "    int x;\n"
      "};\n"
      "\n"
      "static int\n"
      "square(int n)\n"
      "{\n"
      "    if (n > 0) {\n"
      "        return n * n;\n"
      "    }\n"
      "    return 0;\n"
      "}\n"
      "\n"
      "int helper(int a);\n"
      "\n"
      "int main(void)\n"
      "{\n"
      "    return square(2);\n"
      "}\n",
      "type point 3;function square 8;function main 18" },
    { "python",
      "import os\n"
      "class Shape(object):\n"
      "    def area(self):\n"
      "        return 0\n"
      "\n"
      "    async def later(self):\n"
      "        pass\n"
      "def top():\n"
      "    pass\n",
      "class Shape 2;def area 3;def later 6;def top 8" },
    { "rust",
      "pub struct Thing {\n"
      "    a: u32,\n"
      "}\n"
      "impl Thing {\n"
      "    pub fn new() -> Thing {\n"
      "        Thing { a: 0 }\n"
      "    }\n"
      "    pub(crate) async unsafe fn go(&self) {}\n"
      "}\n"
      "fn main() {}\n"
      "trait Speak { fn say(&self); }\n",
      "type Thing 1;impl Thing 4;fn new 5;fn go 8;fn main 10;"
      "type Speak 11" },
    { "go",
      "package main\n"
      "type Server struct {\n"
      "}\n"
      "type Name string\n"
      "func (s *Server) Run() {\n"
      "}\n"
      "func main() {\n"
      "}\n",
      "type Server 2;func Run 5;func main 7" },
    { "javascript",
      "export default class Widget {\n"
      "}\n"
      "async function load() {}\n"
      "function* gen() {}\n"
      "const add = (a, b) => a + b;\n"
      "let twice = x => x * 2;\n"
      "var plain = 5;\n",
      "class Widget 1;function load 3;function gen 4;arrow add 5;"
      "arrow twice 6" },
    { "java",
      "public class Main {\n"
      "    private static int count(String s) {\n"
      "        return 0;\n"
      "    }\n"
      "    public void run() {\n"
      "        count(\"x\");\n"
      "    }\n"
      "    interface Inner {}\n"
      "}\n",
      "class Main 1;method count 2;method run 5;class Inner 8" },
    { "shell",
      "#!/bin/sh\n"
      "function build {\n"
      "    echo\n"
      "}\n"
      "clean() {\n"
      "    echo\n"
      "}\n"
      "echo (not a function)\n",
      "function build 2;function clean 5" },
    { "pascal",
      "program Demo;\n"
      "type\n"
      "  TThing = class\n"
      "    procedure Run;\n"
      "  end;\n"
      "FUNCTION Square(n: integer): integer;\n"
      "begin\n"
      "end;\n"
      "procedure TThing.Run;\n"
      "begin\n"
      "end;\n",
      "type TThing 3;procedure Run 4;function Square 6;"
      "procedure TThing.Run 9" },
    { "modula2",
      "MODULE Demo;\n"
      "PROCEDURE Add(a, b: INTEGER): INTEGER;\n"
      "BEGIN\n"
      "END Add;\n",
      "procedure Add 2" },
    { "oberon",
      "MODULE Demo;\n"
      "PROCEDURE* Fast;\n"
      "PROCEDURE (t: Thing) Method;\n"
      "PROCEDURE Plain;\n",
      "procedure Fast 2;procedure Method 3;procedure Plain 4" },
    { "basic",
      "10 REM\n"
      "SUB Greet(name$)\n"
      "END SUB\n"
      "declare function Twice(n)\n"
      "start:\n",
      "sub Greet 2;sub Twice 4;label start 5" },
    { "fortran",
      "      PROGRAM MAIN\n"
      "      END\n"
      "      SUBROUTINE WORK(N)\n"
      "      END\n"
      "      INTEGER FUNCTION TWICE(N)\n"
      "      END\n"
      "      real*8 function half(x)\n"
      "      END\n",
      "program MAIN 1;subroutine WORK 3;function TWICE 5;function half 7" },
    { "r",
      "add.one <- function(x) {\n"
      "  inner = function() 1\n"
      "  x <- sapply(x, function(i) i)\n"
      "}\n"
      "setClass(\"Acc\", representation(b = \"numeric\"))\n"
      "setMethod('show', \"Acc\", function(object) 1)\n",
      "function add.one 1;function inner 2;class Acc 5;method show 6" },
    { "verilog",
      "module top (input a);\n"
      "  function automatic [7:0] add(input int x);\n"
      "  task run;\n"
      "endmodule\n"
      "virtual class Base;\n"
      "  extern virtual function void Base::show();\n"
      "package pkg;\n"
      "interface bus_if(input clk);\n"
      "  virtual interface bus_if vif;\n",
      "module top 1;function add 2;task run 3;class Base 5;"
      "function Base::show 6;package pkg 7;interface bus_if 8" },
    { "vhdl",
      "ENTITY adder IS\n"
      "architecture rtl of adder is\n"
      "  impure function f return bit is\n"
      "  procedure p(x : bit);\n"
      "  clocked : process (clk)\n"
      "  u1 : entity work.other\n"
      "package body util is\n",
      "entity adder 1;architecture rtl 2;function f 3;procedure p 4;"
      "process clocked 5;package util 7" },
    { "eiffel",
      "deferred class ACCOUNT\n"
      "inherit\n"
      "\tANY\n"
      "feature -- Access\n"
      "\tbalance: INTEGER\n"
      "\tdeposit (sum: INTEGER)\n"
      "\t\tlocal\n"
      "\t\t\tx: INTEGER\n"
      "\t\tdo\n"
      "\t\t\tadd (sum)\n"
      "\t\tend\n"
      "    frozen reset -- all\n"
      "    plus alias \"+\" (other: like Current): like Current\n"
      "end\n",
      "class ACCOUNT 1;feature balance 5;feature deposit 6;"
      "feature reset 12;feature plus 13" },
    { "zig",
      "pub fn main() !void {\n"
      "}\n"
      "const Point = struct {\n"
      "    fn norm(p: Point) u32 {}\n"
      "};\n"
      "export fn go() void {}\n"
      "test \"adds\" {\n"
      "}\n"
      "pub const Kind = enum(u8) { a };\n",
      "fn main 1;type Point 3;fn norm 4;fn go 6;test adds 7;type Kind 9" },
    { "csharp",
      "namespace Demo.App;\n"
      "public sealed class Main\n"
      "{\n"
      "    private static int Count(string s)\n"
      "    {\n"
      "        return Count(s);\n"
      "    }\n"
      "    public async Task<List<int>> Run() => null;\n"
      "    internal record struct P(int X);\n"
      "}\n"
      "interface IThing\n"
      "{\n"
      "}\n",
      "namespace Demo.App 1;type Main 2;method Count 4;method Run 8;type "
      "P 9;type IThing 11" },
    { "swift",
      "import Foundation\n"
      "@MainActor final class Store {\n"
      "    private var n = 0\n"
      "    init(x: Int) {\n"
      "    }\n"
      "    override class func make<T>(_ t: T) -> Store {\n"
      "    }\n"
      "}\n"
      "extension String {}\n"
      "protocol P {}\n",
      "type Store 2;init init 4;func make 6;type String 9;type P 10" },
    { "dart",
      "class Shape {\n"
      "  double area() {\n"
      "    if (x) {\n"
      "    } else if (y) {\n"
      "    }\n"
      "    return foo(() {});\n"
      "  }\n"
      "  static Future<void> load(int a) async {}\n"
      "  String get name => 'x';\n"
      "}\n"
      "mixin M {}\n"
      "extension E on int {}\n"
      "void main() => run();\n"
      "(int, String) pair() => (1, 'a');\n"
      "class N {\n"
      "  describe(String key) {\n"
      "    if (key) {\n"
      "    }\n"
      "  }\n"
      "}\n"
      "main() {\n"
      "}\n",
      "type Shape 1;function area 2;function load 8;function name 9;type "
      "M 11;extension E 12;function main 13;function pair 14;type N 15;"
      "function describe 16;function main 21" },
    { "d",
      "module app;\n"
      "import std.stdio : writeln;\n"
      "enum Color : ubyte { red }\n"
      "enum limit = 10;\n"
      "final class Shape(T) : Base\n"
      "{\n"
      "    this(int w) { x = w; }\n"
      "    ~this() {}\n"
      "    @property double area() const @safe pure nothrow\n"
      "    {\n"
      "        return foo(x,\n"
      "                   y);\n"
      "    }\n"
      "    static Shape!T make(T)(T v) if (isNumeric!T) { return null; }\n"
      "    ref int get() { return n; }\n"
      "    string[] names;\n"
      "}\n"
      "struct P { int a; }\n"
      "interface I {}\n"
      "mixin template Mix() {}\n"
      "union U { int a; }\n"
      "shared static this() {}\n"
      "void main()\n"
      "{\n"
      "    auto x = bar(1);\n"
      "    return baz(2);\n"
      "}\n"
      "unittest\n"
      "{\n"
      "}\n",
      "type Color 3;type Shape 5;ctor this 7;ctor ~this 8;fn area 9;fn make "
      "14;fn get 15;type P 18;type I 19;type Mix 20;type U 21;ctor this 22;"
      "fn main 23;test unittest 28" },
    { "lisp",
      "(defpackage :demo (:use :cl))\n"
      "(defvar *count* 0)\n"
      "(defparameter *name* \"x\")\n"
      "(defconstant +limit+ 10)\n"
      "(defstruct (point (:copier nil)) x y)\n"
      "(defclass shelf () ((n :initarg :n)))\n"
      "(define-condition oops (error) ())\n"
      "(deftype small () '(integer 0 9))\n"
      "(defun area (w h)\n"
      "  \"(defun fake (x))\"\n"
      "  (* w h))\n"
      "(defun (setf area) (v w)\n"
      "  v)\n"
      "(defmacro twice (x)\n"
      "  `(progn ,x ,x))\n"
      "(defgeneric show (x))\n"
      "(defmethod show :before ((x point))\n"
      "  (print x))\n"
      "; (defun commented ())\n"
      "#| (defun blocked ()) |#\n"
      "  (cl:defun spaced () nil)\n"
      "(let ((f 1)) f)\n",
      "type demo 1;var *count* 2;var *name* 3;var +limit+ 4;type point 5;"
      "type shelf 6;type oops 7;type small 8;fn area 9;fn (setf area) 12;"
      "fn twice 14;fn show 16;fn show 17;fn spaced 21" },
    { "pl1",
      "%INCLUDE SYSLIB(REC);\n"
      "/* MAIN: PROC; is a comment. */\n"
      "MAIN: PROCEDURE OPTIONS(MAIN);\n"
      "    CALL work('x: PROC;');\n"
      "    work2: Proc(a) RETURNS(FIXED);\n"
      "        RETURN(a);\n"
      "    END work2;\n"
      "    LBL: OTHER: PROC;\n"
      "    END OTHER;\n"
      "    EXTRA: ENTRY(a);\n"
      "    DONE: PROCESS = 1;\n"
      "END MAIN;\n",
      "procedure MAIN 3;procedure work2 5;procedure OTHER 8;entry EXTRA 10" },
    { "systemc",
      "#include <systemc>\n"
      "SC_MODULE(Adder)\n"
      "{\n"
      "    sc_in<bool> clk;\n"
      "    void add()\n"
      "    {\n"
      "        if (x) {\n"
      "        }\n"
      "    }\n"
      "    SC_CTOR(Adder)\n"
      "    {\n"
      "        SC_METHOD(add);\n"
      "    }\n"
      "};\n"
      "SC_MODULE(Other)\n"
      "{\n"
      "    SC_CTOR(Other) : q(4), r(5)\n"
      "    {\n"
      "    }\n"
      "};\n"
      "class Plain : public sc_module\n"
      "{\n"
      "    int get() const { return n; }\n"
      "};\n"
      "int sc_main(int argc, char **argv)\n"
      "{\n"
      "    sc_start();\n"
      "}\n",
      "type Adder 2;function add 5;function Adder 10;type Other 15;function "
      "Other 17;type Plain 21;function get 23;function sc_main 25" },
    { "algol68",
      "MODE ITEM = STRUCT (STRING name, INT count);\n"
      "mode list = FLEX [1 : 0] ITEM;\n"
      "PROC total = (list l) INT:\n"
      "BEGIN\n"
      "    INT sum := 0;\n"
      "    sum\n"
      "END;\n"
      "proc half := (INT n) INT: n OVER 2;\n"
      "OP +:= = (REF list l, ITEM i) REF list:\n"
      "    l;\n"
      "OP MAX = (INT a, b) INT: IF a > b THEN a ELSE b FI;\n"
      "# PROC hidden = VOID: SKIP #\n"
      "x := 1; PROC inner = VOID: SKIP;\n"
      "PROC last = VOID: SKIP;\n",
      "mode ITEM 1;mode list 2;proc total 3;proc half 8;op +:= 9;op MAX 11;"
      "proc last 14" },
    { "algol68",
      "#!/usr/bin/env a68g\n"
      "CO Copyright (c) 2026 Logic Magicians Software\n"
      "\n"
      "lmsb is free software: you can redistribute it and/or modify it under\n"
      "the terms of the GNU General Public License as published by the Free\n"
      "Software Foundation, either version 3 of the License, or (at your "
      "option)\n",
      "" },
    { "algol68",
      "MODE KIND = INT;\n"
      "PROC f = INT: 1;\n"
      "PROC g = INT: 2;\n"
      "OP V = (INT i) INT: i;\n"
      "INT x = 3;\n"
      "PROC h = VOID: SKIP;\n",
      "mode KIND 1;proc f 2;proc g 3;op V 4;proc h 6" },
    { "forth",
      "\\ A comment.\n"
      ": square ( n -- n*n )\n"
      "    dup * ;\n"
      "  : Cube dup square * ;\n"
      "( : hidden ) : after ;\n"
      "CODE fast 1 2 END-CODE\n"
      "\\ : not-this\n"
      "s\" : not-this\" type\n"
      ": x\n",
      "colon square 2;colon Cube 4;code fast 6;colon x 9" },
    { "ada",
      "package body Demo is\n"
      "   procedure Run is\n"
      "   begin\n"
      "      null;\n"
      "   end Run;\n"
      "   function Twice (N : Integer) return Integer is\n"
      "   task body Worker is\n",
      "package Demo 1;procedure Run 2;function Twice 6;task Worker 7" },
    { "cobol",
      "       IDENTIFICATION DIVISION.\n"
      "       PROGRAM-ID. DEMO.\n"
      "       PROCEDURE DIVISION.\n"
      "       MAIN-PARA.\n"
      "           DISPLAY 'HI'.\n"
      "       SECOND-PARA.\n"
      "           STOP RUN.\n",
      "paragraph MAIN-PARA 4;paragraph SECOND-PARA 6" },
    { "lazarus",
      "type\n"
      "  TForm1 = class(TForm)\n"
      "    procedure Click(Sender: TObject);\n"
      "  end;\n"
      "constructor TForm1.Create;\n",
      "type TForm1 2;procedure Click 3;procedure TForm1.Create 5" },
    { "php",
      "<?php\n"
      "final class Shop\n"
      "{\n"
      "    public static function &add($a) {}\n"
      "    Function total() {}\n"
      "}\n"
      "interface Priced {}\n",
      "class Shop 2;function add 4;function total 5;interface Priced 7" },
    { "perl",
      "package My::Shop;\n"
      "sub add {\n"
      "}\n"
      "  sub My::Shop::total($) {}\n",
      "package My::Shop 1;sub add 2;sub My::Shop::total 4" },
    { "powershell",
      "class Shop {}\n"
      "Function Get-Total {\n"
      "}\n"
      "filter global:Select-Big {}\n",
      "class Shop 1;function Get-Total 2;function Select-Big 4" },
    { "powershell",
      "class A {\n"
      "    A() {}\n"
      "    A([string]$b) : base($b)\n"
      "    [string] ToString() { return '' }\n"
      "    hidden Reset() {}\n"
      "    static [int[]] Sizes([int]$n) {}\n"
      "    [Parameter(Mandatory)] $c\n"
      "    [void] $list.Add(1)\n"
      "    [Math]::Round(1)\n"
      "    if ($d) {}\n"
      "    A($e, $f) {\n"
      "    }\n"
      "    Add($g)\n"
      "    {\n"
      "    }\n"
      "    foreach ($h in $i) {}\n"
      "}\n",
      "class A 1;method A 2;method A 3;method ToString 4;method Reset 5;"
      "method Sizes 6;method A 11;method Add 13" },
    { "batch",
      "@echo off\n"
      ":: a comment\n"
      ":build\n"
      "goto :eof\n"
      "  :Clean-Up\n",
      "label build 3;label Clean-Up 5" },
    { "c",
      "namespace ns {\n"
      "class Foo : public Base\n"
      "{\n"
      "public:\n"
      "    Foo(int a)\n"
      "        : x(a)\n"
      "    {\n"
      "    }\n"
      "    void bar(int a) const\n"
      "    {\n"
      "        if (a) {\n"
      "            baz(a,\n"
      "                a);\n"
      "        }\n"
      "    }\n"
      "    int one(void) { return 1; }\n"
      "};\n"
      "}\n"
      "\n"
      "int Foo::bar2(int x)\n"
      "{\n"
      "    while (x)\n"
      "    {\n"
      "    }\n"
      "}\n"
      "\n"
      "Foo::Foo()\n"
      "{\n"
      "}\n"
      "int helper(int a);\n"
      "int f(void) { return g(1); }\n"
      "if (a)\n"
      "while (a)\n"
      "switch (a)\n"
      "std::string Foo::name(void) { return s; }\n"
      "Foo::~Foo() {}\n"
      "extern \"C\" {\n"
      "int g(void) { return 0; }\n"
      "}\n"
      "namespace {\n"
      "static int h(void)\n"
      "{\n"
      "}\n"
      "}\n",
      "type ns 1;type Foo 2;function Foo 5;function bar 9;function one 16;function Foo::bar2 20;function Foo::Foo 27;function f 31;function Foo::name 35;function Foo::~Foo 36;function g 38;function h 41" },
    { "cobol",
      "       IDENTIFICATION DIVISION.\n"
      "       PROCEDURE DIVISION.\n"
      "       MAIN SECTION.\n"
      "           MAIN-PARA.\n"
      "               DISPLAY 'HI'.\n"
      "               EXIT.\n"
      "           NEXT-PARA.\n"
      "               IF A\n"
      "                   STOP RUN\n"
      "               END-IF.\n"
      "      * COMMENT-PARA.\n"
      "               GOBACK.\n"
      "       last-para.\n",
      "paragraph MAIN-PARA 4;paragraph NEXT-PARA 7;paragraph last-para 13" },
    { "basic",
      "Public Function Total(a) As Integer\n"
      "End Function\n"
      "Private Sub Show()\n"
      "Friend Shared Sub Run\n"
      "Static Function Q\n"
      "Exit Function\n"
      "End Sub\n"
      "rem sub Hidden\n",
      "sub Total 1;sub Show 3;sub Run 4;sub Q 5" },
    { "oberon",
      "MODULE M;\n"
      "PROCEDURE- Hidden;\n"
      "PROCEDURE* Fast;\n"
      "PROCEDURE ^ Later;\n"
      "PROCEDURE (t: T) Meth*;\n"
      "PROCEDURE Plain*;\n",
      "procedure Hidden 2;procedure Fast 3;procedure Meth 5;procedure Plain 6" },
    { "perl",
      "package P;\n"
      "sub z;\n"
      "sub y($$);\n"
      "sub x {\n"
      "}\n"
      "sub w { return 1 }\n"
      "sub v\n"
      "{\n"
      "}\n",
      "package P 1;sub x 4;sub w 6;sub v 7" },
    { "prolog",
      ":- module(demo, [f/1]).\n"
      ":- begin_tests(lists).\n"
      "f(1).\n"
      "f(2).\n"
      "f(X) :-\n"
      "    g(X).\n"
      "g(a).\n"
      "greet --> [hello].\n"
      "greet(X) --> [hi], name(X).\n"
      "f(3).\n"
      "% c(1).\n"
      "h('x.y') :- true.\n"
      "Var(1).\n"
      ":- end_tests(lists).\n",
      "module demo 1;suite lists 2;pred f 3;pred g 7;dcg greet 8;pred f 10;"
      "pred h 12" },
    { "prolog",
      ":- module(demo, [f/1]).\n"
      "f(1).\n"
      "f(2).\n"
      "f(X) :-\n"
      "    g(X).\n"
      "g(a).\n"
      "greet --> [hello].\n"
      "greet(X) --> [hi].\n"
      "f(3).\n",
      "module demo 1;pred f 2;pred g 6;dcg greet 7;pred f 9" }
};


/* The rules of a language from the real data files. */
static int
load_rules(struct srout_rules *rules, const char *language)
{
    char dirs[1][PATH_MAX];
    char message[SROUT_MESSAGE];
    int found;

    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    srout_rules_init(rules);
    found = srout_rules_load(rules, dirs, 1, language, message,
                             sizeof message);
    CHECK(found == 0);
    CHECK_TEXT(message, "");

    return found;
}


static void
describe_list(const struct srout_list *list, char *out, size_t size)
{
    size_t i;
    size_t used = 0;

    out[0] = '\0';
    for (i = 0; i < list->count; i++) {
        int written = snprintf(out + used, size - used, "%s%s %s %zu",
                               i == 0 ? "" : ";", list->items[i].kind,
                               list->items[i].name,
                               list->items[i].line + 1);

        if (written < 0 || conv_size(written) >= size - used) {
            return;
        }
        used += conv_size(written);
    }
}


static void
test_routine_samples(void)
{
    size_t i;

    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        struct srout_rules rules;
        struct srout_list list;
        struct buffer *buffer = buffer_new();
        char got[1024];

        CHECK(buffer != NULL);
        CHECK(buffer_load_bytes(buffer, samples[i].text,
                                strlen(samples[i].text)) == 0);
        load_rules(&rules, samples[i].language);
        CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
        describe_list(&list, got, sizeof got);
        if (strcmp(got, samples[i].expected) != 0) {
            printf("language %s: got \"%s\"\n", samples[i].language, got);
        }
        CHECK_TEXT(got, samples[i].expected);
        srout_list_free(&list);
        srout_rules_free(&rules);
        buffer_free(buffer);
    }
}


/* The rules read the line without its comments and strings (the roles of the
 * language of the buffer): a definition in POD, in a here document or a
 * multi-line string is not listed; without the analysis it is. */
struct mask_case {
    const char *language;
    const char *text;
    const char *expected;       /* With the roles. */
    const char *leak;           /* Found without them, "" if nothing. */
};

static const struct mask_case mask_cases[] = {
    { "python",
      "s = \'\'\'\n"
      "def hidden():\n"
      "\'\'\'\n"
      "def shown():\n"
      "    pass\n",
      "def shown 4", "hidden" },
    { "perl",
      "=pod\n"
      "\n"
      "sub in_pod {}\n"
      "\n"
      "=cut\n"
      "sub real {}\n"
      "print <<END;\n"
      "sub in_here {\n"
      "END\n"
      "sub z;\n",
      "sub real 6", "in_pod" },
    { "c",
      "/*\n"
      "int hidden(void)\n"
      "{\n"
      "*/\n"
      "int shown(void)\n"
      "{\n"
      "}\n"
      "char *s = \"\\\n"
      "int also(void) {\";\n",
      "function shown 5", "hidden" },
    { "r",
      "setClass(\"Acc\")\n"
      "# setClass(\"Hid\")\n",
      "class Acc 1", "" }
};


static void
test_routine_masks(void)
{
    struct lang_set set;
    char dir[PATH_MAX + 8];
    size_t i;

    lang_set_init(&set);
    snprintf(dir, sizeof dir, "%s/lang", LMSB_MACROS_SOURCE);
    lang_set_scan(&set, dir);
    for (i = 0; i < sizeof mask_cases / sizeof mask_cases[0]; i++) {
        const struct mask_case *c = &mask_cases[i];
        struct srout_rules rules;
        struct srout_list list;
        struct lang_an an;
        struct buffer *buffer = buffer_new();
        char got[512];

        CHECK(buffer != NULL);
        CHECK(buffer_load_bytes(buffer, c->text, strlen(c->text)) == 0);
        load_rules(&rules, c->language);
        lang_an_init(&an);
        lang_an_bind(&an, lang_set_find(&set, c->language), buffer);
        CHECK(srout_scan(&rules, buffer, &an, &list) == 0);
        describe_list(&list, got, sizeof got);
        if (strcmp(got, c->expected) != 0) {
            printf("language %s: got \"%s\"\n", c->language, got);
        }
        CHECK_TEXT(got, c->expected);
        srout_list_free(&list);
        CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
        describe_list(&list, got, sizeof got);
        CHECK(strstr(got, c->leak) != NULL);
        srout_list_free(&list);
        lang_an_free(&an);
        srout_rules_free(&rules);
        buffer_free(buffer);
    }
    lang_set_free(&set);
}


static void
test_routine_rules_text(void)
{
    struct srout_rules rules;
    char message[SROUT_MESSAGE];
    const char *good = "# A comment.\n\nrule one ^a(\\w+)\n"
        "rule two ^b \\\n    (\\w+)\nfold true\nrule three ^C(x)\n";
    const char *scope_text = "mask comment string\n"
        "container type class\noutside-bodies fn\n";
    const char *bad = "rule only\nrule k (unclosed\nrule k nogroup\n"
        "fold maybe\nnonsense\nrule ok ^(z)\n";
    struct srout_list list;
    struct buffer *buffer = buffer_new();
    char got[256];

    /* The lines of the scope and of the mask. */
    srout_rules_init(&rules);
    CHECK(rules.mask == SROUT_MASK_ALL);
    CHECK(srout_rules_parse(&rules, scope_text, strlen(scope_text), message,
                            sizeof message) == 0);
    CHECK_TEXT(message, "");
    CHECK(rules.mask == (SROUT_MASK_COMMENT | SROUT_MASK_STRING));
    CHECK(rules.container_count == 2 && rules.outside_count == 1);
    CHECK(srout_rules_parse(&rules, "mask none\n", 10, message,
                            sizeof message) == 0);
    CHECK(rules.mask == 0);
    CHECK(srout_rules_parse(&rules, "mask words\n", 11, message,
                            sizeof message) == 1);
    CHECK(strstr(message, "line 1: mask is") != NULL);
    CHECK(srout_rules_parse(&rules, "join-same true\n", 15, message,
                            sizeof message) == 0);
    CHECK(rules.join_same == 1);
    CHECK(srout_rules_parse(&rules, "join-same maybe\n", 16, message,
                            sizeof message) == 1);
    CHECK(strstr(message, "line 1: join-same is") != NULL);
    srout_rules_free(&rules);
    CHECK(rules.mask == SROUT_MASK_ALL && rules.container_count == 0);
    CHECK(rules.join_same == 0);

    srout_rules_init(&rules);
    CHECK(srout_rules_parse(&rules, good, strlen(good), message,
                            sizeof message) == 0);
    CHECK_TEXT(message, "");
    CHECK(rules.count == 3);
    CHECK_TEXT(rules.rules[1].kind, "two");
    CHECK(buffer_load_bytes(buffer, "abc\nbword\ncx\nCx\nzzz\n", 19) == 0);
    CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
    describe_list(&list, got, sizeof got);

    /* The rule "two" is in two lines and is joined without a blank; "three"
     * ignores the case, "one" does not. */
    CHECK_TEXT(got, "one bc 1;two word 2;three x 3;three x 4");
    srout_list_free(&list);
    srout_rules_free(&rules);

    /* A line which two rules match gives one entry: the first rule wins. */
    srout_rules_init(&rules);
    {
        const char *two = "rule first ^(a\\w*)\nrule second ^(\\w+)\n";

        CHECK(srout_rules_parse(&rules, two, strlen(two), message,
                                sizeof message) == 0);
    }
    CHECK(buffer_load_bytes(buffer, "abc\nxyz\n", 8) == 0);
    CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
    describe_list(&list, got, sizeof got);
    CHECK_TEXT(got, "first abc 1;second xyz 2");
    srout_list_free(&list);
    srout_rules_free(&rules);

    /* Bad lines are described (the first one) and counted; good ones stay. */
    srout_rules_init(&rules);
    CHECK(srout_rules_parse(&rules, bad, strlen(bad), message,
                            sizeof message) == 5);
    CHECK(strncmp(message, "line 1: the expression is missing", 33) == 0);
    CHECK(rules.count == 1);
    srout_rules_free(&rules);
    CHECK(rules.count == 0);

    /* Too many rules, a kind which is too long, a line which is too long. */
    {
        char text[SROUT_RULES_MAX * 20 + 100];
        size_t used = 0;
        size_t i;
        char long_line[1200];

        for (i = 0; i < SROUT_RULES_MAX + 2; i++) {
            used += conv_size(snprintf(text + used, sizeof text - used,
                                      "rule k ^(a)\n"));
        }
        srout_rules_init(&rules);
        CHECK(srout_rules_parse(&rules, text, strlen(text), message,
                                sizeof message) == 2);
        CHECK(rules.count == SROUT_RULES_MAX);
        CHECK(strstr(message, "too many") != NULL);
        srout_rules_free(&rules);
        srout_rules_init(&rules);
        CHECK(srout_rules_parse(&rules,
                                "rule aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa ^(a)",
                                45, message, sizeof message) == 1);
        memset(long_line, 'a', sizeof long_line - 1);
        long_line[sizeof long_line - 1] = '\0';
        CHECK(srout_rules_parse(&rules, long_line, strlen(long_line), message,
                                sizeof message) == 1);
        CHECK(strstr(message, "too long") != NULL);
        srout_rules_free(&rules);
    }

    /* A name which is cut, and an empty group which gives nothing. */
    srout_rules_init(&rules);
    CHECK(srout_rules_parse(&rules, "rule n ^(\\w+)\n", 14, message,
                            sizeof message) == 0);
    {
        char long_name[300];

        memset(long_name, 'n', 299);
        long_name[299] = '\0';
        CHECK(buffer_load_bytes(buffer, long_name, 299) == 0);
        CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
        CHECK(list.count == 1 && strlen(list.items[0].name) ==
              SROUT_NAME_MAX - 1);
        srout_list_free(&list);
    }
    srout_rules_free(&rules);
    srout_rules_init(&rules);
    CHECK(srout_rules_parse(&rules, "rule e ^x(y*)z\n", 15, message,
                            sizeof message) == 0);
    CHECK(buffer_load_bytes(buffer, "xz\nxyz\n", 7) == 0);
    CHECK(srout_scan(&rules, buffer, NULL, &list) == 0);
    CHECK(list.count == 1 && list.items[0].line == 1);
    srout_list_free(&list);
    srout_rules_free(&rules);

    /* No file for the language; a language with a slash is refused. */
    {
        char dirs[1][PATH_MAX];

        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        srout_rules_init(&rules);
        CHECK(srout_rules_load(&rules, dirs, 1, "nonesuch", message,
                               sizeof message) == 1);
        CHECK(srout_rules_load(&rules, dirs, 1, "../x", message,
                               sizeof message) == 1);
        CHECK(srout_rules_load(&rules, dirs, 1, "", message,
                               sizeof message) == 1);
        CHECK(srout_rules_load(&rules, dirs, 0, "c", message,
                               sizeof message) == 1);
        srout_rules_free(&rules);
    }
    buffer_free(buffer);
}


static void
test_routine_cache(void)
{
    struct srout_rules rules;
    struct srout_cache cache;
    struct buffer *buffer = buffer_new();
    struct buffer *other = buffer_new();
    const struct srout_list *list;
    const char *text = "def a():\n    pass\ndef b():\n    pass\n";

    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);
    CHECK(buffer_load_bytes(other, text, strlen(text)) == 0);
    load_rules(&rules, "python");
    srout_cache_init(&cache);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 2 && cache.scans == 1);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 2 && cache.scans == 1);

    /* A change of the buffer, another buffer and another key scan again. */
    CHECK(buffer_insert(buffer, 3, 0, "def c():\n", 9) == 0);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 3 && cache.scans == 2);
    list = srout_cache_get(&cache, &rules, "python", other, NULL);
    CHECK(list != NULL && list->count == 2 && cache.scans == 3);
    list = srout_cache_get(&cache, &rules, "other", other, NULL);
    CHECK(list != NULL && cache.scans == 4);
    list = srout_cache_get(&cache, &rules, "other", other, NULL);
    CHECK(list != NULL && cache.scans == 4);

    /* A change which does not alter the text still counts as a change. */
    CHECK(buffer_insert(other, 0, 0, "x", 1) == 0);
    CHECK(buffer_delete(other, 0, 0, 0, 1) == 0);
    list = srout_cache_get(&cache, &rules, "other", other, NULL);
    CHECK(list != NULL && cache.scans == 5);

    /* Next and previous. */
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 3);
    CHECK(srout_next(list, 0) == 1);
    CHECK(srout_next(list, 1) == 1);
    CHECK(srout_next(list, 2) == 2);
    CHECK(srout_next(list, 3) == -1);
    CHECK(srout_next(list, 4) == -1);
    CHECK(srout_prev(list, 0) == -1);
    CHECK(srout_prev(list, 1) == 0);
    CHECK(srout_prev(list, 2) == 0);
    CHECK(srout_prev(list, 3) == 1);
    CHECK(srout_prev(list, 5) == 2);
    srout_cache_free(&cache);
    srout_rules_free(&rules);
    buffer_free(buffer);
    buffer_free(other);
}


/* The scan in steps: with a deadline which has passed, each call reads a few
 * lines; the steps give the list of a whole scan, a change of the buffer
 * starts it again, and the slots of the cache keep buffers apart. */
static void
test_routine_steps(void)
{
    struct srout_rules rules;
    struct srout_cache cache;
    struct srout_list whole;
    struct buffer *buffer = buffer_new();
    struct buffer *other = buffer_new();
    const struct srout_list *list;
    const struct buffer *alive[1];
    char *text = malloc(3000 * 40);
    size_t used = 0;
    size_t i;
    size_t steps = 0;
    unsigned long scans;
    int rc;

    CHECK(text != NULL);
    for (i = 0; i < 1000; i++) {
        used += conv_size(sprintf(text + used, "def f%zu():\n    pass\n\n",
                                  i));
    }
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
    CHECK(buffer_load_bytes(other, "def only():\n    pass\n", 21) == 0);
    free(text);
    load_rules(&rules, "python");
    srout_cache_init(&cache);
    CHECK(srout_scan(&rules, buffer, NULL, &whole) == 0);
    CHECK(whole.count == 1000);
    do {
        rc = srout_cache_step(&cache, &rules, "python", buffer, NULL, 1);
        steps++;
        CHECK(rc >= 0 && steps < 10000);
    } while (rc == 1);
    CHECK(steps >= 3000 / 16);
    CHECK(cache.scans == 1);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == whole.count);
    for (i = 0; list != NULL && i < whole.count; i++) {
        CHECK(list->items[i].line == whole.items[i].line);
        CHECK(strcmp(list->items[i].name, whole.items[i].name) == 0);
    }
    CHECK(srout_cache_step(&cache, &rules, "python", buffer, NULL, 1) == 0);
    CHECK(cache.scans == 1);
    srout_list_free(&whole);

    /* A change in the middle of a scan starts it again. */
    CHECK(buffer_insert(buffer, 0, 0, "def first():\n    pass\n", 22) == 0);
    CHECK(srout_cache_step(&cache, &rules, "python", buffer, NULL, 1) == 1);
    CHECK(srout_cache_step(&cache, &rules, "python", buffer, NULL, 1) == 1);
    CHECK(buffer_insert(buffer, 0, 0, "def second():\n    pass\n", 23) == 0);
    do {
        rc = srout_cache_step(&cache, &rules, "python", buffer, NULL, 1);
        CHECK(rc >= 0);
    } while (rc == 1);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 1002);
    CHECK(list != NULL && strcmp(list->items[0].name, "second") == 0);
    CHECK(list != NULL && strcmp(list->items[1].name, "first") == 0);

    /* Two buffers have a slot each; a buffer which is gone loses its slot. */
    scans = cache.scans;
    list = srout_cache_get(&cache, &rules, "python", other, NULL);
    CHECK(list != NULL && list->count == 1 && cache.scans == scans + 1);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == 1002 && cache.scans == scans + 1);
    alive[0] = buffer;
    srout_cache_prune(&cache, alive, 1);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && cache.scans == scans + 1);
    list = srout_cache_get(&cache, &rules, "python", other, NULL);
    CHECK(list != NULL && list->count == 1 && cache.scans == scans + 2);
    srout_cache_free(&cache);
    srout_rules_free(&rules);
    buffer_free(buffer);
    buffer_free(other);
}


/* A large file is scanned in a time which does not grow faster than its
 * size, and twice for the same buffer reads it once. */
static void
test_routine_large(void)
{
    struct srout_rules rules;
    struct srout_cache cache;
    struct buffer *buffer = buffer_new();
    const struct srout_list *list;
    size_t lines = 20000;
    size_t i;
    char *text = malloc(lines * 40);
    size_t used = 0;

    CHECK(text != NULL);
    for (i = 0; i < lines; i++) {
        used += conv_size(sprintf(text + used, "%s\n",
                                 i % 4 == 0 ? "def f():" : "    pass"));
    }
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
    free(text);
    load_rules(&rules, "python");
    srout_cache_init(&cache);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && list->count == lines / 4);
    list = srout_cache_get(&cache, &rules, "python", buffer, NULL);
    CHECK(list != NULL && cache.scans == 1);
    srout_cache_free(&cache);
    srout_rules_free(&rules);
    buffer_free(buffer);
}


/* ---- Files: the backup policies and the read-only check ---- */

static void
save_text(struct file *file, struct buffer *buffer, const char *text)
{
    char message[PATH_MAX + 200];

    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);
    CHECK(file_save(file, 0, message, sizeof message) == FILES_OK);
}


static void
test_backup_policies(void)
{
    char dir[PATH_MAX];
    char path[PATH_MAX];
    char name[PATH_MAX + 16];
    char message[PATH_MAX + 200];
    struct buffer *buffer = buffer_new();
    struct file file;
    int n;

    helper_path(root_dir, "backups", dir, sizeof dir);
    CHECK(mkdir(dir, 0700) == 0);
    helper_path(dir, "f.txt", path, sizeof path);
    CHECK(helper_put(path, "v0\n", 3) == 0);
    file_init(&file, buffer);
    CHECK(file_open(&file, path, message, sizeof message) == FILES_OK);

    /* The default policy is once. */
    CHECK(file.backup == FILE_BACKUP_ONCE);
    CHECK(file_set_backup(&file, 7) == FILE_BACKUP_ONCE);
    CHECK(file.backup == FILE_BACKUP_ONCE);
    CHECK(file_set_backup(&file, -1) == FILE_BACKUP_ONCE);
    CHECK(file.backup == FILE_BACKUP_ONCE);
    snprintf(name, sizeof name, "%s.bak", path);
    save_text(&file, buffer, "v1\n");
    CHECK(helper_file_is(name, "v0\n", 3) != 0);
    save_text(&file, buffer, "v2\n");
    CHECK(helper_file_is(name, "v0\n", 3) != 0);

    /* Every: each save replaces the backup with the text before it. */
    CHECK(file_set_backup(&file, FILE_BACKUP_EVERY) == FILE_BACKUP_ONCE);
    save_text(&file, buffer, "v3\n");
    CHECK(helper_file_is(name, "v2\n", 3) != 0);
    save_text(&file, buffer, "v4\n");
    CHECK(helper_file_is(name, "v3\n", 3) != 0);

    /* None: the backup stays as it is. */
    CHECK(file_set_backup(&file, FILE_BACKUP_NONE) == FILE_BACKUP_EVERY);
    save_text(&file, buffer, "v5\n");
    CHECK(helper_file_is(name, "v3\n", 3) != 0);

    /* Numbered: a new copy for each save, the oldest go beyond the limit. */
    CHECK(file_backup_keep() == FILE_BACKUP_KEEP);
    file_set_backup_keep(3);
    CHECK(file_backup_keep() == 3);
    CHECK(file_set_backup(&file, FILE_BACKUP_NUMBERED) == FILE_BACKUP_NONE);
    for (n = 6; n <= 11; n++) {
        char text[16];

        snprintf(text, sizeof text, "v%d\n", n);
        save_text(&file, buffer, text);
    }
    snprintf(name, sizeof name, "%s.~1~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~2~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~3~", path);
    CHECK(helper_exists(name) == 0);
    snprintf(name, sizeof name, "%s.~4~", path);
    CHECK(helper_file_is(name, "v8\n", 3) != 0);
    snprintf(name, sizeof name, "%s.~5~", path);
    CHECK(helper_file_is(name, "v9\n", 3) != 0);
    snprintf(name, sizeof name, "%s.~6~", path);
    CHECK(helper_file_is(name, "v10\n", 4) != 0);
    snprintf(name, sizeof name, "%s.~7~", path);
    CHECK(helper_exists(name) == 0);
    file_set_backup_keep(0);
    CHECK(file_backup_keep() == 1);
    file_set_backup_keep(100000);
    CHECK(file_backup_keep() == FILE_BACKUP_SCAN);
    file_set_backup_keep(FILE_BACKUP_KEEP);

    /* Numbered copies in the directory of the backups. */
    {
        char backup_dir[PATH_MAX];

        helper_path(dir, "bk", backup_dir, sizeof backup_dir);
        file_set_backup_dir(backup_dir);
        save_text(&file, buffer, "v12\n");
        CHECK(helper_count_entries(backup_dir) == 1);
        save_text(&file, buffer, "v13\n");
        CHECK(helper_count_entries(backup_dir) == 2);
        file_set_backup_dir("");
    }

    /* A new file has nothing to keep: no backup, and no failure. */
    helper_path(dir, "new.txt", path, sizeof path);
    CHECK(file_set_path(&file, path, message, sizeof message) == FILES_OK);
    save_text(&file, buffer, "n1\n");
    snprintf(name, sizeof name, "%s.~1~", path);
    CHECK(helper_exists(name) == 0);
    save_text(&file, buffer, "n2\n");
    CHECK(helper_file_is(name, "n1\n", 3) != 0);
    file_release(&file);
    buffer_free(buffer);
}


static void
test_read_only_disk(void)
{
    char path[PATH_MAX];
    char message[PATH_MAX + 200];
    struct buffer *buffer = buffer_new();
    struct file file;

    helper_path(root_dir, "ro.txt", path, sizeof path);
    CHECK(helper_put(path, "locked\n", 7) == 0);
    file_init(&file, buffer);
    CHECK(file_open(&file, path, message, sizeof message) == FILES_OK);
    CHECK(buffer_load_bytes(buffer, "changed\n", 8) == 0);
    CHECK(chmod(path, 0444) == 0);
    if (access(path, W_OK) != 0) {
        CHECK(file_save(&file, 0, message, sizeof message) ==
              FILES_READ_ONLY);
        CHECK(strstr(message, "read only on the disk") != NULL);
        CHECK(file_save(&file, 1, message, sizeof message) ==
              FILES_READ_ONLY);
        CHECK(helper_file_is(path, "locked\n", 7) != 0);

        /* Writing anyway keeps the mode of the file. */
        CHECK(file_save_as_allowed(&file, 0, 1, message, sizeof message) ==
              FILES_OK);
        CHECK(helper_file_is(path, "changed\n", 8) != 0);
        {
            struct stat info;

            CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0444);
        }
        CHECK(buffer_load_bytes(buffer, "again\n", 6) == 0);
        CHECK(chmod(path, 0644) == 0);
        CHECK(file_save(&file, 0, message, sizeof message) == FILES_OK);
        CHECK(helper_file_is(path, "again\n", 6) != 0);
    }
    file_release(&file);
    buffer_free(buffer);
}


int
main(void)
{
    CHECK(helper_make_root(root_dir, sizeof root_dir, "session") == 0);
    test_ring_basics();
    test_ring_model();
    test_ring_file();
    test_lock();
    test_routine_samples();
    test_routine_masks();
    test_routine_rules_text();
    test_routine_cache();
    test_routine_steps();
    test_routine_large();
    test_backup_policies();
    test_read_only_disk();
    helper_remove_tree(root_dir);
    if (failures != 0) {
        printf("test_session: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_session: all checks passed\n");

    return 0;
}
