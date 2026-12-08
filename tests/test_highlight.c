/* Copyright (c) 2026 Logic Magicians Software */
/*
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
 * Unit test of syntax highlighting (src/highlight.[ch], item C27): the roles
 * of the bytes of lines of C, Python, shell, JSON, Java, JavaScript and
 * Eiffel (and Zig, C#, Swift, Dart) as the cache gives them
 * (a table), the invariant that the roles from the cache are the roles of a
 * scan from the top of the file after every edit (edits at every place of
 * comments and strings, lines inserted and deleted, joins and splits, and a
 * model test with random edits on random text), the number of lines scanned
 * for an edit in a buffer of 300000 lines, the switch, the size limit and its
 * notice, the language of a buffer, and the key Alt-V.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "highlight.h"
#include "keynames.h"
#include "macro_lang.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define MAX_LINES 2000
#define MAX_TEXT 400

static struct editor editor;


static struct bufent *
entry(void)
{
    return editor.buffers.active;
}


static void
start(const char *language)
{
    char dirs[EDITOR_DIRS][PATH_MAX];

    CHECK(editor_init(&editor, 80, 25) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    highlight_choose(&editor.highlight, entry(), language);
}


static void
stop(void)
{
    editor_free(&editor);
}


static void
load(const char *text)
{
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
}


/* The roles of a line as letters, from the cache; "-" when there are none. */
static void
cached_letters(size_t line, char *out, size_t size)
{
    const unsigned char *roles;
    size_t length = highlight_line(&editor.highlight, entry(), line, &roles);
    size_t i;

    if (roles == NULL) {
        snprintf(out, size, "-");

        return;
    }
    for (i = 0; i < length && i + 1 < size; i++) {
        out[i] = LANG_ROLE_LETTERS[roles[i]];
    }
    out[i] = '\0';
}


/* ---- The table ---- */

struct row {
    const char *language;
    const char *text;       /* Lines are separated by "\n". */
    const char *letters;    /* The roles of the lines, separated by "~". */
};

/* . plain, c comment, s string, h character, k keyword, n number, p
 * preprocessor. */
static const struct row rows[] = {
    { "c", "int x = 42;", "kkk.....nn." },
    { "c", "/* a */ int", "ccccccc.kkk" },
    { "c", "/* a\nb */ x\nint", "cccc~cccc..~kkk" },
    { "c", "// c\nint", "cccc~kkk" },
    { "c", "// c \\\nstill\nint", "cccccc~ccccc~kkk" },
    { "c", "s = \"a\\\"b\";", "....ssssss." },
    { "c", "\"abc\\\nde\"\nint", "sssss~sss~kkk" },
    { "c", "c = 'x' + '\\n';", "....hhh...hhhh." },
    { "c", "#define A 1\nint", "ppppppppppp~kkk" },
    { "c", "#define A \\\n  1\nint", "ppppppppppp~ppp~kkk" },
    { "c", "x = 0x1f + 1.5e-3;", "....nnnn...nnnnnn." },
    { "c", "#include <a.h> // c", "pppppppppppppppcccc" },
    { "python", "def f(x):  # c", "kkk........ccc" },
    { "python", "s = \"\"\"a\nb\"\"\"\nx", "....ssss~ssss~." },
    { "python", "if x == 1:\n    return 'a'", "kk......n.~....kkkkkk.sss" },
    { "shell", "if [ -f a ]; then # c", "kk...........kkkk.ccc" },
    { "shell", "echo \"a b\" # c", "kkkk.sssss.ccc" },
    { "json", "{\"a\": [1, true, null]}", ".sss...n..kkkk..kkkk.." },
    { "json", "{\"k\": \"v\"}", ".sss..sss." },
    { "java", "int x = 42; // c", "kkk.....nn..cccc" },
    { "java", "/* a\nb */ class A {}", "cccc~cccc.kkkkk....." },
    { "java", "String s = \"a\\\"b\"; char c = '\\n';",
      "...........ssssss..kkkk.....hhhh." },
    { "java", "s = \"\"\"\ntext \"q\"\n\"\"\"; return null;",
      "....sss~ssssssss~sss..kkkkkk.kkkk." },
    { "java", "long n = 0xFFL + 1_000 + 1.5e-3f;",
      "kkkk.....nnnnn...nnnnn...nnnnnnn." },
    { "javascript", "const $if = 'a\\'b'; // c",
      "kkkkk.......ssssss..cccc" },
    { "javascript", "s = `a ${x}\nif` + 0x1F;", "....sssssss~sss...nnnn." },
    { "javascript", "/* a\n// b */ return null;",
      "cccc~ccccccc.kkkkkk.kkkk." },
    { "javascript", "x = \"a // b\" === undefined;",
      "....ssssssss.....kkkkkkkkk." },
    { "eiffel", "x := 42 -- do", ".....nn.ccccc" },
    { "eiffel", "IF a Then b END", "kk...kkkk...kkk" },
    { "eiffel", "Current.x := Void; Result := True",
      "kkkkkkk......kkkk..kkkkkk....kkkk" },
    { "eiffel", "do_it ends _if", ".............." },
    { "eiffel", "-- it's \"x\nif", "cccccccccc~kk" },
    { "eiffel", "s := \"a%\"b%N%/65/\" -- c", ".....sssssssssssss.cccc" },
    { "eiffel", "s := \"abc%\n   %def\" x", ".....sssss~ssssssss.." },
    { "eiffel", "s := \"ab%\n%\" + x -- c", ".....ssss~ss.....cccc" },
    { "eiffel", "c := '%N' + '%'' + 'a' + '%/65/'",
      ".....hhhh...hhhh...hhh...hhhhhhh" },
    { "eiffel", "x := 1_000 + 0xFF + 0b101 + 1.5e-3 + .5",
      ".....nnnnn...nnnn...nnnnn...nnnnnn...nn" },
    { "eiffel", "when 1..5 then", "kkkk.n..n.kkkk" },
    { "eiffel", "s := \"[\n  say \"hi\" -- no ]\" here\n]\"\nif",
      ".....ss~ssssssssssssssssssssssss~ss~kk" },
    { "eiffel", "t := \"{  \nif\n  }\")\nend", ".....ssss~ss~ssss.~kkk" },
    { "eiffel", "p (\"[\") ; q (\"{x}\") -- c",
      "...sss.......sssss..cccc" },
    { "d", "int x = 42; // c",
      "kkk.....nn..cccc" },
    { "d", "/// doc\nvoid f() {}",
      "ccccccc~kkkk......." },
    { "d", "/* a */ int y; /* b\nc */ x",
      "ccccccc.kkk....cccc~cccc.." },
    { "d", "/+ a /+ b +/ c +/ int x;",
      "ccccccccccccccccc.kkk..." },
    { "d", "/+ a\n/+ b +/\nc +/ int",
      "cccc~ccccccc~cccc.kkk" },
    { "d", "/** d */ /++ e +/ int",
      "cccccccc.cccccccc.kkk" },
    { "d", "/* /+ */ int /+ /* +/ x",
      "cccccccc.kkk.cccccccc.." },
    { "d", "s = \"a\\\"b\"; t = \"c\nd\"; x",
      "....ssssss......ss~ss..." },
    { "d", "s = r\"a\\\" ~ `b\\` ~ x\"0A 1f\";",
      "....sssss...ssss...ssssssss." },
    { "d", "s = `a\nb` ~ c;",
      "....ss~ss....." },
    { "d", "s = q\"(a (b) c)\" ~ q\"[a [b] c]\";",
      "....ssssssssssss...ssssssssssss." },
    { "d", "s = q\"{a {b} c}\" ~ q\"<a <b> c>\";",
      "....ssssssssssss...ssssssssssss." },
    { "d", "s = q\"(a (b\nc) d)\" ~ x;",
      "....sssssss~ssssss....." },
    { "d", "s = q\"/a/\" ~ q\"|b|\" ~ q\"!c!\";",
      "....ssssss...ssssss...ssssss." },
    { "d", "s = q\"EOS\nsay \"hi\" EOS\nEOS\" ~ \"x\"; int",
      "....sssss~ssssssssssss~ssss...sss..kkk" },
    { "d", "s = q{int a = {1};} ~ q{a\nb}; int",
      "....sssssssssssssss...sss~ss..kkk" },
    { "d", "c = 'a'; d = '\\n'; e = '\\u00e9'; f = '\\''; g = '\"';",
      "....hhh......hhhh......hhhhhhhh......hhhh......hhh." },
    { "d", "n = 1_000 + 0xFF_u + 0b1010 + 0x1.8p3 + 1.5e-3f + 7L + 2i + 3.0;",
      "....nnnnn...nnnnnn...nnnnnn...nnnnnnn...nnnnnnn...nn...nn...nnn." },
    { "d", "a[1..5]; 10.to!int; x.length; x.init; x.is",
      "..n..n...nn....kkk........................" },
    { "d", "@safe @nogc @property int f(); @myAttr(1) class C {}",
      "ppppp.ppppp.ppppppppp.kkk......ppppppp.n..kkkkk....." },
    { "d", "#line 5 \"a.d\"\nint x;",
      "ppppppppsssss~kkk..." },
    { "d", "#!/usr/bin/env rdmd\nvoid main() {}",
      "ppppppppppppppppppp~kkkk.........." },
    { "d", "foreach_reverse (auto x; xs) { scope(exit) y(); }",
      "kkkkkkkkkkkkkkk..kkkk..........kkkkk............." },
    { "d", "immutable shared pure nothrow __gshared template mixin alias",
      "kkkkkkkkk.kkkkkk.kkkk.kkkkkkk.kkkkkkkkk.kkkkkkkk.kkkkk.kkkkk" },
    { "d", "ubyte byte ushort short uint int ulong long float double real cre"
      "al",
      "kkkkk.kkkk.kkkkkk.kkkkk.kkkk.kkk.kkkkk.kkkk.kkkkk.kkkkkk.kkkk.kkkkk" },
    { "d", "version (unittest) { debug writeln(__FILE__, __LINE__); } unittes"
      "t {}",
      "kkkkkkk..kkkkkkkk....kkkkk.........kkkkkkkk..kkkkkkkk.....kkkkkkkk..." },
    { "d", "module a.b; import std.stdio : writeln; static this() {}",
      "kkkkkk......kkkkkk......................kkkkkk.kkkk....." },
    { "prolog",
      "len([], 0). % c",
      "........n...ccc" },
    { "prolog",
      "/* a\nb */ x. /* c */ y.",
      "cccc~cccc....ccccccc..." },
    { "prolog",
      ":- use_module(library(lists)).\n:- dynamic counter/1. % c\nf"
      "oo :- bar.",
      "pppppppppppppppppppppppppppppp~ppppppppppppppppppppppccc~..."
      "........" },
    { "prolog",
      "p(X) :- X = 'it''s', Y = \"a\"\"b\", Z = `c\\`d`.",
      "............sssssss......ssssss......ssssss." },
    { "prolog",
      "q :- X = 'a \\\n  b', Y = \"c\nd.",
      ".........ssss~ssss......ss~.." },
    { "prolog",
      "r(0'a, 0'\\n, 0''', 0' , 0'\\\\, 0'%).",
      "..hhh..hhhh..hhhh..hhh..hhhh..hhh.." },
    { "prolog",
      "s(16'FF, 0x1F, 0b101, 0o17, 1.5e3, 1.0Inf, 1_000, 12).",
      "..nnnnn..nnnn..nnnnn..nnnn..nnnnn..nnnnnn..nnnnn..nn.." },
    { "prolog",
      "t :- \\+ foo, X is 7 mod 2, findall(A, member(A, L), R), nl.",
      "...............kk.n.kkk.n..kkkkkkk....kkkkkk............kk." },
    { "prolog",
      "u(X0, _Y, Is, mod) --> [a], { write(X0) }, !.",
      "..............kkk.............kkkkk.........." },
    { "prolog",
      "v :- X = '%', Y = \"/*\", % c\n  true. /* d",
      ".........sss......ssss..ccc~..kkkk..cccc" },
    { "prolog",
      "w :- a, X = 1.\nw :- Y = 2.5.",
      "............n.~.........nnn." },
    { "lisp", "(defun f (x) ; c", ".kkkkk.......ccc" },
    { "lisp", "#| a #| b |# c |# (if x 1)", "ccccccccccccccccc..kk...n." },
    { "lisp", "(format t \"a\\\"b\" |c d|)", ".kkkkkk.k.ssssss.sssss." },
    { "lisp", "(list #\\a #\\Space #\\( :key 'sym)",
      ".kkkk.hhh.hhhhhhh.hhh.pppp.hhhh." },
    { "lisp", "(+ 1 -2 1/2 1.5d0 a-1)", "...n.nn.nnn.nnnnn....." },
    { "pl1", "/* a */ x = 1; /* b\nc */ y",
      "ccccccc.....n..cccc~cccc.." },
    { "pl1", "/* a /* b */ c */",
      "cccccccccccc....." },
    { "pl1", "s = 'it''s' || 'x'; t = '101'B; u = ''B;",
      "....sssssss....sss......sssss.......ss.." },
    { "pl1", "s = 'a\nb'; x",
      "....ss~.ssss" },
    { "pl1", "DCL X FIXED BINARY(31) INIT(1.5E3);",
      "kkk...kkkkk.kkkkkk.nn..kkkk.nnnnn.." },
    { "pl1", "dcl x bit(8) init('1010'b) static;",
      "kkk...kkk.n..kkkk.ssssss...kkkkkk." },
    { "pl1", "n = 10 + 1.5E-3 + 101B + 2I + .5 + 1e5;",
      "....nn...nnnnnn...nnnn...nn...nn...nnn." },
    { "pl1", "a.end = p->do + x.if;",
      "....................." },
    { "pl1", "P: PROC OPTIONS(MAIN); END P;",
      "...kkkk.kkkkkkk.kkkk...kkk..." },
    { "pl1", "%INCLUDE X; %IF A %THEN\n%DCL Y;\nx",
      "ppppppppppppppppppppppp~ppppppp~." },
    { "pl1", "if a then do; call f(x); end; else return;",
      "kk...kkkk.kk..kkkk.......kkk..kkkk.kkkkkk." },
    { "pl1", "select (x); when (1) do; end; otherwise; end;",
      "kkkkkk......kkkk..n..kk..kkk..kkkkkkkkk..kkk." },
    { "pl1", "on error begin; signal condition(c); end; goto done;",
      "kk.kkkkk.kkkkk..kkkkkk.kkkkkkkkk.....kkk..kkkk......" },
    { "pl1", "DCL P PTR BASED, Q POINTER, R ENTRY, S CTL, T AUTOMATIC, "
      "U CHAR(2) VAR;",
      "kkk...kkk.kkkkk....kkkkkkk....kkkkk....kkk....kkkkkkkkk....kkkk."
      "n..kkk." },
    { "pl1", "DO I = 1 TO 5 BY 2 WHILE (A) UNTIL (B);",
      "kk.....n.kk.n.kk.n.kkkkk.....kkkkk....." },
    { "systemc", "SC_MODULE(M) { sc_in<bool> clk; };",
      "kkkkkkkkk......kkkkk.kkkk........." },
    { "systemc", "SC_CTOR(M) { SC_METHOD(f); sensitive << clk; }",
      "kkkkkkk......kkkkkkkkk.....kkkkkkkkk.........." },
    { "systemc", "SC_THREAD(t); SC_CTHREAD(c, clk.pos()); wait(); "
      "next_trigger();",
      "kkkkkkkkk.....kkkkkkkkkk................kkkk....kkkkkkkkkkkk..." },
    { "systemc", "sc_signal<sc_uint<8> > s; sc_bv<4> b; sc_lv<4> l; "
      "sc_logic x;",
      "kkkkkkkkk.kkkkkkk.n.......kkkkk.n.....kkkkk.n.....kkkkkkkk..." },
    { "systemc", "sc_time t(1.5, SC_NS); sc_fixed<8, 4> f; sc_bigint<70> g;",
      "kkkkkkk...nnn..kkkkk...kkkkkkkk.n..n.....kkkkkkkkk.nn...." },
    { "systemc", "int sc_main(int c, char **v) { sc_start(); sc_stop(); }",
      "kkk.kkkkkkk.kkk....kkkk........kkkkkkkk....kkkkkkk....." },
    { "systemc", "sc_trace(tf, z, \"z\"); sc_clock k(\"k\", 10, SC_NS);",
      "kkkkkkkk........sss...kkkkkkkk...sss..nn..kkkkk.." },
    { "systemc", "ev.notify(); p->wait; q.sensitive; sc_core::sc_time u;",
      "...................................kkkkkkk..kkkkkkk..." },
    { "systemc", "int x = 42; // c\nchar *s = \"a\\\"b\";",
      "kkk.....nn..cccc~kkkk......ssssss." },
    { "systemc", "s = R\"(a \"q\"\nb)\" + u8R\"(c)\"; /* d */ 'x'",
      "....ssssssss~sss...ssssssss..ccccccc.hhh" },
    { "systemc", "#include <systemc>\nusing namespace sc_core;",
      "pppppppppppppppppp~kkkkk.kkkkkkkkk.kkkkkkk." },
    { "algol68", "BEGIN x := 42 END", "kkkkk......nn.kkk" },
    { "algol68", "begin if x then y fi end", "kkkkk.kk...kkkk...kk.kkk" },
    { "algol68", "x := 1 # c # + 2; y", ".....n.ccccc...n..." },
    { "algol68", "# a\nb # x\nIF", "ccc~ccc..~kk" },
    { "algol68", "CO a CO IF; co b co fi", "ccccccc.kk..ccccccc.kk" },
    { "algol68", "CO a\nb CO x\nIF", "cccc~cccc..~kk" },
    { "algol68", "COMMENT a COMMENT b comment c comment",
      "ccccccccccccccccc...ccccccccccccccccc" },
    { "algol68", "|| a || x ||\nb || y", "ccccccc...cc~cccc.." },
    { "algol68", "s := \"a\"\"b\" + \"c\"; x", ".....ssssss...sss..." },
    { "algol68", "s := \"a\nb\" IF", ".....ss~.ssss" },
    { "algol68", "n := 16r1F + 1.5e-3 + 2r101 + .5 + 10 + 3.0",
      ".....nnnnn...nnnnnn...nnnnn...nn...nn...nnn" },
    { "algol68", "count co_x cop commentx begin_x beginx Begin",
      "............................................" },
    { "algol68", "PR read \"x.a68\" PR IF", "pppppppppppppppppp.kk" },
    { "algol68", "#!/usr/bin/env a68g\nIF", "ccccccccccccccccccc~kk" },
    { "algol68", "x #! y # IF", "..cccccc.kk" },
    { "algol68", "a := b =: c ::= d /= e =/= f",
      "............................" },
    { "algol68", "OP +:= = (REF INT a) VOID: SKIP",
      "kk........kkk.kkk....kkkk..kkkk" },
    { "algol68", "CASE x IN 1, 2 OUT 3 ESAC; FOR i FROM 1 TO 3 DO OD",
      "kkkk...kk.n..n.kkk.n.kkkk..kkk...kkkk.n.kk.n.kk.kk" },
    { "forth", ": square ( n -- n*n ) dup * ;",
      "k........cccccccccccc.kkk.k.k" },
    { "forth", "Dup SWAP ?DO Loop 2dup >r 1+ 0=",
      "kkk.kkkk.kkk.kkkk.kkkk.kk.kk.kk" },
    { "forth", "foo \\ a comment (x\ndrop \\",
      "....cccccccccccccc~kkkk.c" },
    { "forth", "\\x dup a\\ b \\ c",
      "...kkk......ccc" },
    { "forth", "(x) a(b ( a ) dup ( ) drop",
      "........ccccc.kkk.ccc.kkkk" },
    { "forth", "( a\nb \n) dup ( x ) drop",
      "ccc~cc~c.kkk.ccccc.kkkk" },
    { "forth", "x s\" a b\" dup .\" c\" dup",
      "..sssssss.kkk.sssss.kkk" },
    { "forth", "x S\" a \" c\" b\" C\" b\" abort\" c\" z\" c\"",
      "..ssssss.sssss.sssss.sssssssss.sssss" },
    { "forth", "s\"x dup a.\" b .( text) dup .( a\nb)",
      "....kkk.......ssssssss.kkk.ssss~.." },
    { "forth", "x s\\\" a\\\"b\" dup .( a)b",
      "..sssssssss.kkk.sssss." },
    { "forth", "( a)b dup x ( a)b) dup",
      "cccc..kkk...cccc...kkk" },
    { "forth", "x s\" unclosed\ndup",
      "..sssssssssss~kkk" },
    { "forth", "42 -5 +7 $FF #10 %101 0x1F &12",
      "nn.nn.nn.nnn.nnn.nnnn.nnnn.nnn" },
    { "forth", "1. 3.14e0 1e $-ff -$ff .5 1.5E-3",
      "nn.nnnnnn.nn.nnnn.nnnn.nn.nnnnnn" },
    { "forth", "1+ 2dup 0= 1- - + e5 .. 0x $ -$ %2 $g",
      "kk.kkkk.kk.kk.k.k...................." },
    { "forth", "12abc 1.2.3 %102 #1f 0xg 1e5x -",
      "..............................k" },
    { "forth", "'a' '\xc3\xa9' ' foo 'ab' 'a '' '''",
      "hhh.hhhh.k................hhh" },
    { "forth", "[char] 'A' [if] [then] :noname does>",
      "kkkkkk.hhh.kkkk.kkkkkk.kkkkkkk.kkkkk" },
    { "forth", "x dup foo\\bar \\",
      "..kkk.........c" },
    { "r", "x <- 42L # c", ".....nnn.ccc" },
    { "r", "if (TRUE) NULL else NA_real_",
      "kk..kkkk..kkkk.kkkk.kkkkkkkk" },
    { "r", "is.if(x.1, if.x, .5, 0x1F, 1e-3)",
      ".................nn..nnnn..nnnn." },
    { "r", "s <- 'a\\'# b' ; \"c\nd\" # e",
      ".....ssssssss...ss~ss.ccc" },
    { "r", "p <- r\"(a\\)\" ; x <- 1", ".....sssssss........n" },
    { "r", "q <- R'[a' ]\n]' if", ".....sssssss~ss.kk" },
    { "r", "`a # b` <- r\"{}\" # c", "sssssss....sssss.ccc" },
    { "verilog", "module m; // c", "kkkkkk....cccc" },
    { "verilog", "/* a\nb */ wire w;", "cccc~cccc.kkkk..." },
    { "verilog", "a = 8'hFF + 4'b1?x0 + '0;",
      "....nnnnn...nnnnnnn...nn." },
    { "verilog", "d = 16'sd12 + 10ns + 1.5e-3;",
      "....nnnnnnn...nnnn...nnnnnn." },
    { "verilog", "x = int'(y) + '{default: 0};",
      "....kkk.........kkkkkkk..n.." },
    { "verilog", "$display(\"a\\\"b // \", $x); // e",
      ".........ssssssssss.......cccc" },
    { "verilog", "`define W 8\n`uvm_info(\"a\", endfunction)",
      "ppppppppppp~..........sss..kkkkkkkkkkk." },
    { "verilog", "`define M(a) \\\n  (a) // c\nwire x;",
      "pppppppppppppp~ppppppcccc~kkkk..." },
    { "verilog", "`ifdef SIM\n  `include \"a.vh\"\n`endif",
      "pppppppppp~ppppppppppp" "ssssss~pppppp" },
    { "verilog", "x = `W + `__LINE__; `else", "....................ppppp" },
    { "verilog", "a = 'hFF + 'd10 + 'sb1 + 'x;",
      "....nnnn...nnnn...nnnn...nn." },
    { "verilog", "always_ff @(posedge clk) q <= d;",
      "kkkkkkkkk...kkkkkkk............." },
    { "vhdl", "Entity e IS -- c", "kkkkkk...kk.cccc" },
    { "vhdl", "/* a\nb */ signal s : BIT;", "cccc~cccc.kkkkkk.....kkk." },
    { "vhdl", "if clk'event and clk = '1' then",
      "kk...........kkk.......hhh.kkkk" },
    { "vhdl", "c := std_logic'('0') & x'(1);",
      ".....kkkkkkkkk..hhh.......n.." },
    { "vhdl", "s <= \"a\"\"-- b\" & x\"F\"; -- c",
      ".....sssssssss....sss..cccc" },
    { "vhdl", "n := 16#FF# + 1_000 + 2#1010_1010# + 1.5E-3;",
      ".....nnnnnn...nnnnn...nnnnnnnnnnnn...nnnnnn." },
    { "zig", "const x: u32 = 42; // c", "kkkkk..........nn..cccc" },
    { "zig", "/// doc\npub fn f() void {}", "ccccccc~kkk.kk............" },
    { "zig", "s = \"a\\\"b\"; c = '\\n';", "....ssssss......hhhh." },
    { "zig", "x =\n    \\\\say \"hi\" // no\n    \\\\two\n;",
      "...~....ssssssssssssssss~....sssss~." },
    { "zig", "@export(@as(u8, 0x1F), .{}); export",
      "................nnnn.........kkkkkk" },
    { "zig", "1_000 + 0b101 + 1.5e-3 + 0..5",
      "nnnnn...nnnnn...nnnnnn...n..n" },
    /* Holes, counted delimiters, patterns and attributes (C101 to
     * C105). */
    { "csharp", "s = $\"a {x[\"k\"]} b\"; int",
      "....ssss...sss..sss..kkk" },
    { "csharp", "s = $\"{f(\")\")} {{x}}\"; int",
      "....ss...sss..sssssss..kkk" },
    { "csharp", "s = $\"{d:yyyy \\\"x\\\"}|\"; int",
      "....ss..ssssssssssssss..kkk" },
    { "csharp", "s = $@\"{p[\"a\"]}\n{{ {1}\"; int",
      "....sss...sss..~sss.n.s..kkk" },
    { "csharp", "s = $$\"\"\"\n{ {{a[\"}\"]}} }\n\"\"\"; int",
      "....sssss~ss....sss...ss~sss..kkk" },
    { "csharp", "s = \"\"\"\"\"\n\"\"\"\" x\n\"\"\"\"\"; int",
      "....sssss~ssssss~sssss..kkk" },
    { "csharp", "[Fact]\n[A(\"]\")] int x;\nf([B] int y);",
      "pppppp~pppppppp.kkk...~..ppp.kkk...." },
    { "csharp", "x = a[i];\n[1, 2];\n[\"a\"] = 1,",
      ".........~.n..n..~.sss....n." },
    { "swift", "s = \"a \\(f(\"b)\")) c\"; nil",
      "....sss....ssss..sss..kkk" },
    { "swift", "s = #\"\\#(g(\"#\")) \\(no)\"#; nil",
      "....ss.....sss..ssssssss..kkk" },
    { "swift", "s = \"\"\"\n\\(a[\"\"\"b\"\"\"])\n\"\"\"; nil",
      "....sss~....sssssss..~sss..kkk" },
    { "swift", "r = /a\"b\\/[0-9]/; nil",
      "....ssssssssssss..kkk" },
    { "swift", "x = a / b / c // d",
      "..............cccc" },
    { "swift", "return /x{2}/\ny = #/ \"a\" /b /#; nil",
      "kkkkkk.ssssss~....ssssssssssss..kkk" },
    { "dart", "s = 'a ${m['k']} b'; var",
      "....sss....sss..sss..kkk" },
    { "dart", "s = \"${f(\"}\")}${'x'}\" ; var",
      "....s....sss....sss.s...kkk" },
    { "dart", "s = '''\n${a['''b''']} \\${no\n'''; var",
      "....sss~....sssssss..ssssss~sss..kkk" },
    { "r", "x <- r\"---(a )\" )--\" )---\"; if",
      ".....sssssssssssssssssssss..kk" },
    { "r", "x <- R'--[\n]' ]-' ]--'; if",
      ".....sssss~sssssssssss..kk" },
    { "csharp", "int x = 42; // c", "kkk.....nn..cccc" },
    { "csharp", "var s = @\"a\\\" + 1;", "kkk.....sssss...n." },
    { "csharp", "@\"x \"\"q\"\" y\nz\" + 1", "sssssssssss~ss...n" },
    { "csharp", "s = $@\"a\"\"\nb\"; int", "....ssssss~ss..kkk" },
    { "csharp", "s = @\"\"; t = @\"\"\"\"; int",
      "....sss......sssss..kkk" },
    { "csharp", "x = $\"v={x}\" + '\\''; y = 'a';",
      "....ssss...s...hhhh......hhh." },
    { "csharp", "s = \"\"\"\n  say \"hi\" \\\n  \"\"\"; return;",
      "....sss~ssssssssssss~sssss..kkkkkk." },
    { "csharp", "#region A\nclass @class {}", "ppppppppp~kkkkk.........." },
    { "csharp", "/// <summary>\nstring? s = null;",
      "ccccccccccccc~kkkkkk......kkkk." },
    { "csharp", "x = 1_000m + 0xFFul + 1.5e-3f;",
      "....nnnnnn...nnnnnn...nnnnnnn." },
    { "swift", "let x: Int = 42 // c", "kkk..........nn.cccc" },
    { "swift", "/* a /* b */ c */ var", "ccccccccccccccccc.kkk" },
    { "swift", "s = \"a\\(b)\\\"\" + 1", "....ss....sss...n" },
    { "swift", "s = \"\"\"\n  \"q\" x\n  \"\"\"; nil",
      "....sss~sssssss~sssss..kkk" },
    { "swift", "r = #\"a\\\" + \"#; nil", "....ssssssssss..kkk" },
    { "swift", "r = ##\"a\"# b\"## + 1", "....sssssssssss...n" },
    { "swift", "#if DEBUG\n@objc func f($0)", "kkk......~kkkkk.kkkk......" },
    { "swift", "x = 0x1F + 1_000 + 1.5e-3", "....nnnn...nnnnn...nnnnnn" },
    { "swift", "case .a: // c", "kkkk.....cccc" },
    { "dart", "var x = 42; // c", "kkk.....nn..cccc" },
    { "dart", "s = 'a\\'b' + \"c\";", "....ssssss...sss." },
    { "dart", "s = '''\nit's\n''' + r'\\'; var",
      "....sss~ssss~sss...ssss..kkk" },
    { "dart", "/* a /* b */ c */ new", "ccccccccccccccccc.kkk" },
    { "dart", "var $r = r\"x\\\" + 1; // c", "kkk......sssss...n..cccc" },
    { "dart", "xr'a'", "..sss" },
    { "dart", "x = 0xFF + 1.5e-3;", "....nnnn...nnnnnn." },
    { "dart", "@override\nFuture<void> f() async => await g();",
      ".........~.......kkkk......kkkkk....kkkkk....." },
    { "php", "<?php $x = 42; // c", "ppppp......nn..cccc" },
    { "php", "<p>it's</p>\n<?php echo 'a';\n?>\n<b class=\"if\">",
      "...........~ppppp.kkkk.sss.~pp~.........ssss." },
    { "php", "<?= $if ?> if", "ppp.....pp..." },
    { "php", "<?php # a ?> if", "ppppp.ccccpp..." },
    { "php", "<?php\n#[Route('/a]')]\nfunction f() {}",
      "ppppp~ppppppppppppppp~kkkkkkkk......." },
    { "php", "<?php\n$s = <<<EOT\n  it's $x\n  EOT;\necho 1;",
      "ppppp~.....ssssss~sssssss..~sssss.~kkkk.n." },
    { "php", "<?php\nf(<<<'END'\nEND\n, \"a\nif\\\" b\");",
      "ppppp~..ssssssss~sss~..ss~sssssss.." },
    { "php", "<?php\n/* ?> */ IF (TRUE) {}",
      "ppppp~cccccccc.kk..kkkk...." },
    { "perl", "my $x = \"a#b\"; # c", "kk......sssss..ccc" },
    { "perl", "$n = $#list + $\"; # c", "..................ccc" },
    { "perl", "$s =~ s/'#\"/x/g; # c", "......ssssssss...ccc" },
    { "perl", "if (/^#/) { y => qw(a b) }",
      "kk..ssss.........sssssss.." },
    { "perl", "s{'}{#}; $a = $h{q} / 2 / $s;",
      "sssssss...............n......" },
    { "perl", "print <<EOF . \"x\";\n  it's\nEOF\nmy $y = $a << 2;",
      "kkkkk.sssss...sss.~ssssss~sss~kk............n." },
    { "perl", "print <<~\"END\";\n  a\n  END\nz",
      "kkkkk.ssssssss.~sss~sssss~." },
    { "perl", "=head1 NAME\nit's =cut\n=cut\nmy $x;",
      "ccccccccccc~ccccccccc~cccc~kk...." },
    { "perl", "$x = 'a\nif' . $h{s};", ".....ss~sss........." },
    { "perl", "1;\n__END__\n'x", "n.~ccccccc~cc" },
    { "powershell", "$a = \"x`\"y\" # c", ".....ssssss.ccc" },
    { "powershell", "<#\nif #>\nIF ($x -eq 1) {}",
      "cc~ccccc~kk.....kkk.n...." },
    { "powershell", "Where-Object { $_.if }", "..................kk.." },
    { "powershell", "$s = @\"\n a \"b\" `\n\"@ + 1\n$x",
      ".....ss~ssssssss~ss...n~.." },
    { "powershell", "'a''#b' + `# x", "sssssss...hh.." },
    { "powershell", "# a `\nif", "ccccc~kk" },
    { "php", "<p class=\"a\">it's</p><!-- if\n<b> -->if",
      ".........sss.........ccccccc~ccccccc.." },
    { "php", "<a href=\"<?= $u ?>\" id=\"b\">if",
      "........sppp....pps....sss..." },
    { "php", "<!-- <?php echo 1 ?> if --> if",
      "cccccppppp.kkkk.n.ppccccccc..." },
    { "php", "<? echo 1; ?><?xml if=\"1\"?>",
      "pp.kkkk.n..pp.........sss.." },
    { "php", "<?php\n$s = \"a $x {$y[\"k\"]} ${z} $o->p $q[0] \\$no\"; if",
      "ppppp~.....sss..s....sss..s....s.....s...n.ssssss..kk" },
    { "php", "<?php\n$s = 'no $x';",
      "ppppp~.....sssssss." },
    { "php", "<?php\n$s = <<<A\n $x {$y} z\nA;\n$t = <<<'B'\n $x\nB;",
      "ppppp~.....ssss~s..s....ss~s.~.....ssssss~sss~s." },
    { "php", "<?php\nf(<<<A, <<<B\nif\nA\nfor\nB\n); if",
      "ppppp~..ssss..ssss~ss~s~sss~s~...kk" },
    { "php", "<?php\n$o->list(); A::new(); $o?->print; if",
      "ppppp~..................................kk" },
    { "php", "<?php\nfunction &echo() {} const DEFAULT = 1; const int N = 2;",
      "ppppp~kkkkkkkk............kkkkk...........n..kkkkk.kkk.....n." },
    { "powershell", "\"a $(f \")\" 'b') c\" + 1",
      "sss....sss.sss.sss...n" },
    { "powershell", "\"x $(\nif ($a) { \")\" }\n) y\" # c",
      "sss..~kk........sss..~.sss.ccc" },
    { "powershell", "@\"\n$( \"q\" )\n\"@ + 1",
      "ss~...sss..~ss...n" },
    { "powershell", "@'\n$(\n'@ + 1",
      "ss~ss~ss...n" },
    { "powershell", "x#y a#if # c",
      ".........ccc" },
    { "powershell", "$a = -1 + 1-2 + $b-3 -eq -4.5; utf-8",
      "......n...n.n........kkk..nnn......." },
    { "batch", "REM if \"x", "ccccccccc" },
    { "batch", "@echo off & rem it's", ".kkkk.kkk...cccccccc" },
    { "batch", ":: a ^\nif exist x", "cccccc~kk.kkkkk.." },
    { "batch", ":loop\ngoto loop", "ppppp~kkkk.pppp" },
    { "batch", "IF \"%1\"==\"\" echo rem :: x",
      "kk.spps..ss.kkkk........." },
    { "batch", "echo ^\"a don't %TEMP%", "kkkk.hh........pppppp" },
    { "batch", "iff x then & rem y", "kkk...kkkk...ccccc" },
    /* The cases of items C97 and C98. */
    { "perl",
      "$x =~\n    /a # '\n    b/x; # c",
      ".....~....ssssss~ssssss...ccc" },
    { "perl",
      "f($x,\n/\n'#\n/x); # c",
      ".....~s~ss~s....ccc" },
    { "perl",
      "$a = first_one /^ '\n# \"\n$/x, @l; # c",
      "...............ssss~sss~ss.......ccc" },
    { "perl",
      "if (?a\n'#?x) { } # c",
      "kk..ss~sss.......ccc" },
    { "perl",
      "$x =~ s,a'\n#,b,g; # c",
      "......ssss~ssss...ccc" },
    { "perl",
      "$x =~ m:a'\n#:; # c",
      "......ssss~ss..ccc" },
    { "perl",
      "qw < a ' >; # c",
      "ssssssssss..ccc" },
    { "perl",
      "s ~a'~b~; # c",
      "ssssssss..ccc" },
    { "perl",
      "$x = $a\n/ 2; # c\n$y",
      ".......~..n..ccc~.." },
    { "perl",
      "$h{a}\n    / $n; # c",
      ".....~..........ccc" },
    { "batch",
      "setdos /x-3\necho %PATH%",
      "kkkkkk....n~kkkk......." },
    { "batch",
      "setdos /x-3\nsetdos /x0\necho %PATH%",
      "kkkkkk....n~kkkkkk....~kkkk.pppppp" },
    { "batch",
      "setdos /x-5\necho a ^ rem x",
      "kkkkkk....n~kkkk...hh....." },
    { "batch",
      "setdos /x-7\necho x\nset a=\" %b%",
      "kkkkkk....n~kkkk..~kkk.....ppp" },
    { "batch",
      "setdos /p$\necho %2$ %$",
      "kkkkkk....~kkkk.ppp.pp" },
    { "perl", "$x =~ s,/?$_,,;\nif", "......ssss..ss.~kk" },
    { "perl", "m@^/a(b/)@; split(m:/:, $x);",
      "ssssssssss..kkkkk.ssss......" },
    { "perl", "split(/\n'#\n/x, $s); # c", "kkkkk.s~ss~s........ccc" },
    { "perl", "$x\n    / 2; # c\nif", "..~......n..ccc~kk" },
    { "batch", "  else rem '", "..kkkk.ccccc" },
    { "perl", "s <a> <'>; y < 3; # c", "sssssssss......n..ccc" },
    { "perl", "$x =~ s{\n # ' q\n}{y}g; # c", "......ss~ssssss~ssss...ccc" },
    { "perl", "@a = qw(\nif #\n); # c", ".....sss~ssss~s..ccc" },
    { "perl", "$a =~ /\n'#\n/x; if", "......s~ss~s...kk" },
    { "perl", "s {a'} {#}g; # c", "ssssssssss...ccc" },
    { "perl", "@x = qw (a if); # c", ".....sssssssss..ccc" },
    { "perl", "$f = any /#'/, @l; # c", ".........ssss......ccc" },
    { "perl", "if (?a'#?) { m?'? } # c", "kk..sssss....ssss...ccc" },
    { "perl", "$x = $y ? 1 : 2; # c", "..........n...n..ccc" },
    { "perl",
      "format STDOUT =\n@<<< it's\n$a, \"b\"\n.\nif",
      "kkkkkk.........~sssssssss~.......~s~kk" },
    { "perl", "print <<\"a b\";\nif\na b\nif", "kkkkk.sssssss.~ss~sss~kk" },
    { "perl",
      "print <<A, <<'B';\n$x\nA\n$x\nB\nif",
      "kkkkk.sss..sssss.~..~s~ss~s~kk" },
    { "perl",
      "\"a $x{k} @y ${z} $h->[0] \\$n $\" . '$x'",
      "sss.....s..s....s.......sssssss...ssss" },
    { "perl", "qq{$x} . q{$x} . /^$x$/", "sss..s...sssss........." },
    { "perl", "print <<E;\na $x b\nE", "kkkkk.sss.~ss..ss~s" },
    { "perl",
      "(y => 1, if => 2, s => 3); # c",
      "......n........n.......n...ccc" },
    { "perl",
      "$h{q} + $h{ y } + $h{print}; # c",
      ".............................ccc" },
    { "perl", "$a = shift // 0; # c", ".....kkkkk....n..ccc" },
    { "perl", "sub y { -s $f } # c", "kkk.............ccc" },
    { "perl", "x(if) if 1;", "k.kk..kk.n." },
    { "batch",
      "echo %VAR% !x! %1 %~dp0 %* 5%% %if%",
      "kkkk.ppppp.ppp.pp.ppppp.pp.....pppp" },
    { "batch", "for %%i in (a) do rem it's", "kkk.ppp.kk.....kk.cccccccc" },
    { "batch", "if x==y rem it's", "kk....k.cccccccc" },
    { "batch", "if not defined X rem '", "kk.kkk.kkkkkkk...ccccc" },
    { "batch", "if exist a (b) else rem '", "kk.kkkkk.......kkkk.ccccc" },
    { "batch", "echo a %+ rem it's", "kkkk......cccccccc" },
    { "batch", "echo do rem x", "kkkk........." },
    { "batch", "iff 1 == 1 then rem '", "kkk.n....n.kkkk.ccccc" },
    { "batch", "text\nif rem \"\nendtext\nif x", "kkkk~ssssssss~kkkkkkk~kk.." },
    { "batch", "echo \030\" if", "kkkk.hh..." },
    { "batch", "echo \342\206\221\" if", "kkkk.hhhh..." },
    { "batch", "echo a ^ rem it's", "kkkk...hh........" },
    { "batch",
      "setdos /e~ /c`\nset a=~\" ` rem '",
      "kkkkkk...hh...~kkk...hh...ccccc" },
    { "batch",
      "goto end\ncall :sub a\ngosub x\ncall prog",
      "kkkk.ppp~kkkk.pppp..~kkkkk.p~kkkk....." },
    { "batch", "echo if for 50 (a) & set x=1", "kkkk.................kkk...n" },
    { "batch", "echo 100% sure, 5% off", "kkkk.................." },
    { "batch", "if exist a (b) else rem '", "kk.kkkkk.......kkkk.ccccc" },
    /* The faults of the colors of C139. */
    { "basic", "rem x\nREM y\nRem z\nprint 1 ' c\nremote = 1",
      "ccccc~ccccc~ccccc~kkkkk.n.ccc~.........n" },
    { "shell", "echo a#b", "kkkk...." },
    { "shell", "echo $# $? # c", "kkkk.......ccc" },
    { "shell", "echo ${#x} # c", "kkkk.......ccc" },
    { "shell", "echo x # c\n# d", "kkkk...ccc~ccc" },
    { "r", "`a b\nc` x", "ssss~ss.." },
    { "pascal", "x := $FF;\n{$IFDEF X}\nbegin", ".....nnn.~pppppppppp~kkkkk" },
    { "lazarus", "x := $FF;\n{$IFDEF X}\nbegin",
      ".....nnn.~pppppppppp~kkkkk" }
};


static void
split_expected(const char *letters, char parts[][MAX_TEXT], size_t *count)
{
    const char *at = letters;

    *count = 0;
    for (;;) {
        size_t n = strcspn(at, "~");

        memcpy(parts[*count], at, n);
        parts[*count][n] = '\0';
        (*count)++;
        if (at[n] == '\0') {
            break;
        }
        at += n + 1;
    }
}


static void
test_table(void)
{
    size_t i;

    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char parts[16][MAX_TEXT];
        size_t count;
        size_t line;

        start(rows[i].language);
        load(rows[i].text);
        split_expected(rows[i].letters, parts, &count);
        CHECK(buffer_line_count(editor.buffer) == count);
        for (line = 0; line < count; line++) {
            char got[MAX_TEXT];

            cached_letters(line, got, sizeof got);
            if (strcmp(got, parts[line]) != 0) {
                printf("  row %zu (%s) line %zu: got %s\n", i,
                       rows[i].language, line, got);
            }
            CHECK_TEXT(got, parts[line]);
        }
        stop();
    }
}


/* The setting lang::batch::jp4nt: "^" is the escape of cmd without it, and
 * the command separator of 4NT with it, blanks or not.  A buffer which is
 * shown is colored again when the setting changes. */
static void
test_jp4nt(void)
{
    static const struct {
        const char *text;
        const char *cmd;
        const char *jp4nt;
    } cases[] = {
        { "echo a ^ rem it's", "kkkk...hh........",
          "kkkk.....cccccccc" },
        { "echo a^rem it's", "kkkk..hh.......",
          "kkkk...cccccccc" }
    };
    size_t i;
    size_t line;
    int pass;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char parts[16][MAX_TEXT];
        size_t count;

        start("batch");
        load(cases[i].text);
        for (pass = 0; pass < 3; pass++) {
            if (pass > 0) {
                CHECK(editor_command(&editor, pass == 1 ?
                          "language_param batch jp4nt true" :
                          "language_param batch jp4nt false") == 0);
            }
            split_expected(pass == 1 ? cases[i].jp4nt : cases[i].cmd, parts,
                           &count);
            for (line = 0; line < count; line++) {
                char got[MAX_TEXT];

                cached_letters(line, got, sizeof got);
                if (strcmp(got, parts[line]) != 0) {
                    printf("  jp4nt case %zu pass %d line %zu: got %s\n", i,
                           pass, line, got);
                }
                CHECK_TEXT(got, parts[line]);
            }
        }
        stop();
    }
}



/* ---- The invariant: the cache gives what a scan from the top gives ---- */

static char reference[MAX_LINES][MAX_TEXT];
static size_t reference_count;
static unsigned long seed_state = 1;


static size_t
rnd(size_t n)
{
    seed_state = seed_state * 6364136223846793005ul + 1442695040888963407ul;

    return (seed_state >> 33) % n;
}


static const struct language *
language_named(const char *name)
{
    const struct lang_set *set = macro_lang_languages(&editor.macros);
    const struct language *lang = set != NULL ? lang_set_find(set, name) : NULL;

    CHECK(lang != NULL);

    return lang;
}


/* Scan the whole buffer from the top, as the scanner is meant to be used. */
static void
build_reference(const struct language *lang)
{
    struct lang_state state;
    size_t lines = buffer_line_count(editor.buffer);
    size_t line;

    memset(&state, 0, sizeof state);
    CHECK(lines <= MAX_LINES);
    reference_count = lines < MAX_LINES ? lines : MAX_LINES;
    for (line = 0; line < reference_count; line++) {
        size_t length = 0;
        const char *text = buffer_line_text(editor.buffer, line, &length);
        unsigned char roles[MAX_TEXT];
        size_t i;

        CHECK(length < MAX_TEXT);
        if (length >= MAX_TEXT) {
            length = MAX_TEXT - 1;
        }
        lang_scan_line(lang, &state, text, length, roles);
        for (i = 0; i < length; i++) {
            reference[line][i] = LANG_ROLE_LETTERS[roles[i]];
        }
        reference[line][length] = '\0';
    }
}


/* Whether the line from the cache is the line of the reference. */
static int
line_agrees(size_t line)
{
    char got[MAX_TEXT];

    cached_letters(line, got, sizeof got);
    if (strcmp(got, reference[line]) != 0) {
        printf("  line %zu: got %s, wanted %s\n", line, got, reference[line]);

        return 0;
    }

    return 1;
}


/* Ask for the last line, then every line in a random order. */
static int
all_agree(const struct language *lang)
{
    size_t lines;
    size_t k;
    int good = 1;

    build_reference(lang);
    lines = reference_count;
    good = line_agrees(lines - 1);
    for (k = 0; k < lines; k++) {
        good = line_agrees(rnd(lines)) != 0 && good != 0;
    }
    for (k = lines; k > 0; k--) {
        good = line_agrees(k - 1) != 0 && good != 0;
    }

    return good;
}


/* Ask for some lines only, so that the cache stays partly out of date. */
static int
some_agree(const struct language *lang, size_t count)
{
    size_t k;
    int good = 1;

    build_reference(lang);
    for (k = 0; k < count; k++) {
        good = line_agrees(rnd(reference_count)) != 0 && good != 0;
    }

    return good;
}


/* The line and offset of an absolute offset in a text. */
static void
position_of(const char *text, size_t at, size_t *line, size_t *offset)
{
    size_t i;

    *line = 0;
    *offset = 0;
    for (i = 0; i < at; i++) {
        if (text[i] == '\n') {
            (*line)++;
            *offset = 0;
        } else {
            (*offset)++;
        }
    }
}


/* The text with lines of filler before it and after it. */
static char *
padded(const char *text, size_t before, size_t after)
{
    size_t length = strlen(text) + (before + after) * 4 + 1;
    char *out = calloc(1, length);
    size_t i;

    CHECK(out != NULL);
    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i < before; i++) {
        strcat(out, "x;\n");
    }
    strcat(out, text);
    for (i = 0; i < after; i++) {
        strcat(out, "y;\n");
    }

    return out;
}


static const char *const edits[] = {
    "/*", "*/", "\"", "'", "\n", "//", "\\\n", "#", "\"\"\"", "*", "/",
    "{", "}", "(*", "*)", "#[", "]", "r#\"", "\"#", "--", ";", "pragma"
};

#define EDIT_COUNT (sizeof edits / sizeof edits[0])


/* Every place of a text, every kind of edit: the text is loaded, all lines
 * are asked for, one edit is made, and then the last line first and the rest
 * in a random order.  The last two kinds delete one and two bytes. */
static void
test_every_place(const char *language, const char *base, size_t before,
                 size_t after, size_t step)
{
    char *text = padded(base, before, after);
    const struct language *lang;
    size_t length;
    size_t at;

    if (text == NULL) {
        return;
    }
    length = strlen(text);
    start(language);
    lang = language_named(language);
    for (at = 0; at <= length; at += step) {
        size_t kind;

        for (kind = 0; kind < EDIT_COUNT + 2; kind++) {
            size_t line;
            size_t offset;
            size_t end_line;
            size_t end_offset;
            size_t cut = kind - EDIT_COUNT + 1;

            load(text);
            CHECK(all_agree(lang) != 0);
            position_of(text, at, &line, &offset);
            if (kind < EDIT_COUNT) {
                CHECK(buffer_insert(editor.buffer, line, offset, edits[kind],
                                    strlen(edits[kind])) == 0);
            } else if (at + cut <= length) {
                position_of(text, at + cut, &end_line, &end_offset);
                CHECK(buffer_delete(editor.buffer, line, offset, end_line,
                                    end_offset) == 0);
            }
            if (all_agree(lang) == 0) {
                printf("  (after edit %zu at %zu in %s)\n", kind, at,
                       language);
            }
        }
    }
    stop();
    free(text);
}


static const char c_base[] =
    "int a; /* open\n  middle \"x\" line\n  close */ int b;\n"
    "\"str \\\" more\" 'c' // end\n#define X \\\n  more\nint z = 1;\n"
    "char *s = \"multi\\\nline\";\n// c \\\ncontinued\nint q;\n";

static const char python_base[] =
    "def f(x):\n    s = \"\"\"doc\n    more\"\"\"\n    t = 'a' # c\n"
    "    return '''b\nc''' + \"d\"\n";

static const char shell_base[] =
    "if [ -f a ]; then # c\n  echo \"a b\n  c\" 'd'\nfi\n# end \\\nmore\n";

static const char lazarus_base[] =
    "{$mode objfpc} { open\n  middle 'x' line\n  close } (* a\n b *) "
    "'str''s'#13^A // end\nx := $FF + 1.5e-3;\n(*$H+*) {$IFDEF\nX}\n";

static const char oberon_base[] =
    "MODULE M; (* a (* b\n c *) d *) VAR s: ARRAY 4 OF CHAR;\n"
    "BEGIN s := \"x\"; y := 0FFH + 1.5D-3; z := 'q' END M.\n";

static const char ada_base[] =
    "pragma Pack (R,\n  S); -- c\nC := 'a'; X := A'Length + 16#FF#;\n"
    "S := \"a\"\"b\"; pragma X (\"a;b\");\n";

static const char rust_base[] =
    "#[derive(\n  Debug)] struct S; /* a /* b\n c */ d */ let s = r#\"raw\n"
    "\"x\"#; let c = 'x'; let l: &'a T;\n#![allow(x)]\n"
    "let b = br\"q\"; // end\n";


static const char eiffel_base[] =
    "s := \"[\n  one ]\" -- x\n]\" t := \"abc%\n  %def\" -- c\n"
    "c := '%'' u := \"{\n }\" x\n }\" + 1_0\n";

static const char csharp_base[] =
    "s = @\"a \"\"b\n  c\"\"\"; t = \"d\"; /* e\n f */\n"
    "u = $\"\"\"\n g \"\" h\n\"\"\"; // i\n#if X\n";


static void
test_places(void)
{
    test_every_place("c", c_base, 0, 0, 1);
    test_every_place("c", c_base, 62, 130, 3);
    test_every_place("python", python_base, 0, 0, 1);
    test_every_place("python", python_base, 63, 70, 3);
    test_every_place("shell", shell_base, 0, 0, 1);
    test_every_place("shell", shell_base, 60, 70, 3);
    test_every_place("lazarus", lazarus_base, 0, 0, 1);
    test_every_place("lazarus", lazarus_base, 60, 70, 3);
    test_every_place("oberon", oberon_base, 0, 0, 1);
    test_every_place("oberon", oberon_base, 60, 70, 3);
    test_every_place("ada", ada_base, 0, 0, 1);
    test_every_place("ada", ada_base, 60, 70, 3);
    test_every_place("rust", rust_base, 0, 0, 1);
    test_every_place("rust", rust_base, 60, 70, 3);
    test_every_place("eiffel", eiffel_base, 0, 0, 1);
    test_every_place("eiffel", eiffel_base, 60, 70, 3);
    test_every_place("csharp", csharp_base, 0, 0, 1);
    test_every_place("csharp", csharp_base, 60, 70, 3);
}


/* Lines inserted and deleted, joined and split, at many lines. */
static void
test_lines(void)
{
    char *text = padded(c_base, 60, 140);
    size_t lines;
    size_t line;
    size_t length = 0;
    const struct language *lang;

    if (text == NULL) {
        return;
    }
    start("c");
    lang = language_named("c");
    load(text);
    lines = buffer_line_count(editor.buffer);
    for (line = 0; line + 1 < lines; line += 3) {
        CHECK(all_agree(lang) != 0);
        CHECK(buffer_join_lines(editor.buffer, line) == 0);
        CHECK(all_agree(lang) != 0);
        CHECK(buffer_split_line(editor.buffer, line, 3) == 0);
        CHECK(all_agree(lang) != 0);
        CHECK(buffer_insert_lines(editor.buffer, line, "/* c\n", 5) == 0);
        CHECK(some_agree(lang, 4) != 0);
        CHECK(buffer_delete_lines(editor.buffer, line, 1) == 0);
        CHECK(some_agree(lang, 4) != 0);
        CHECK(buffer_insert_lines(editor.buffer, line, "x */\n", 5) == 0);
        CHECK(all_agree(lang) != 0);
        CHECK(buffer_delete_lines(editor.buffer, line, 2) == 0);
        CHECK(all_agree(lang) != 0);
        buffer_line_text(editor.buffer, line, &length);
        CHECK(buffer_split_line(editor.buffer, line,
                                line % 5 < length ? line % 5 : length) == 0);
        CHECK(some_agree(lang, 6) != 0);
        CHECK(buffer_replace_line(editor.buffer, line, "\"open", 5) == 0);
        CHECK(all_agree(lang) != 0);
        lines = buffer_line_count(editor.buffer);
    }
    stop();
    free(text);
}



/* The memo of the state after the line scanned last must not outlive an
 * edit of that line. */
static void
test_memo(void)
{
    const struct language *lang;

    start("c");
    lang = language_named("c");
    load("a;\nb;\nc;\nd;\ne;\nf;\n");
    build_reference(lang);
    CHECK(line_agrees(3) != 0);
    CHECK(buffer_insert(editor.buffer, 3, 0, "/*", 2) == 0);
    build_reference(lang);
    CHECK(line_agrees(4) != 0);
    CHECK(line_agrees(3) != 0);
    CHECK(strcmp(reference[4], "cc") == 0);

    /* An edit in a line after the memo leaves it good. */
    CHECK(buffer_insert(editor.buffer, 5, 0, "*/", 2) == 0);
    build_reference(lang);
    CHECK(line_agrees(5) != 0);
    CHECK(line_agrees(4) != 0);
    stop();
}


/* A checkpoint which differs from the old one only in a part of the state:
 * the old states after it must not be taken as right. */
static void
test_stale_states(void)
{
    const struct language *lang;
    char text[4096];
    size_t i;

    /* A directive which goes on over the line at the checkpoint. */
    text[0] = '\0';
    for (i = 0; i < 63; i++) {
        strcat(text, "x;\n");
    }
    strcat(text, "#define A \\\nint y;\nint z;\n");
    for (i = 0; i < 70; i++) {
        strcat(text, "y;\n");
    }
    start("c");
    lang = language_named("c");
    load(text);
    CHECK(all_agree(lang) != 0);
    CHECK(buffer_delete(editor.buffer, 63, 10, 63, 11) == 0);
    build_reference(lang);
    CHECK(line_agrees(64) != 0);
    CHECK(line_agrees(buffer_line_count(editor.buffer) - 1) != 0);
    CHECK(all_agree(lang) != 0);
    CHECK(buffer_insert(editor.buffer, 63, 10, "\\", 1) == 0);
    CHECK(all_agree(lang) != 0);
    stop();

    /* A nested comment which has another depth only. */
    text[0] = '\0';
    for (i = 0; i < 62; i++) {
        strcat(text, "x;\n");
    }
    strcat(text, "/* /* /* x */\ny\n*/ a\n*/ b\nw;\n");
    for (i = 0; i < 70; i++) {
        strcat(text, "y;\n");
    }
    start("rust");
    lang = language_named("rust");
    load(text);
    CHECK(all_agree(lang) != 0);
    CHECK(buffer_delete(editor.buffer, 62, 0, 62, 3) == 0);
    build_reference(lang);
    CHECK(line_agrees(buffer_line_count(editor.buffer) - 1) != 0);
    CHECK(line_agrees(64) != 0);
    CHECK(line_agrees(65) != 0);
    CHECK(strcmp(reference[64], "cc..") == 0);
    CHECK(all_agree(lang) != 0);
    CHECK(buffer_insert(editor.buffer, 62, 0, "/* ", 3) == 0);
    CHECK(all_agree(lang) != 0);
    stop();
}


/* ---- The model test ---- */

static const char *const pieces[] = {
    "int", "x", " = ", "1", "42", ";", "/*", "*/", "//", "\"", "'", "\\",
    "#define", "{", "}", " ", "\t", "str", "0x1f", "\"\"\"", "'''", "#",
    "if", "(", ")", "`", "r\"", "{$", "}", "(*", "*)", "#13", "^A", "$FF",
    "pragma", ";", "#[", "]", "#![", "r#\"", "\"#", "--", "'a", "16#", "BEGIN",
    "begin", "END", "\"[", "]\"", "\"{", "}\"", "%", "%\"", "<?php ", "?>",
    "<<<A", "<<B", "A", "B", "=pod", "=cut", "$", "@\"", "\"@", "<#", "#>",
    "$(", "{$", "<<<B", "<!--", "-->", "<a b=\""
};


static size_t
random_line(char *out, size_t size)
{
    size_t count = rnd(8);
    size_t used = 0;
    size_t k;

    out[0] = '\0';
    for (k = 0; k < count; k++) {
        const char *piece = pieces[rnd(sizeof pieces / sizeof pieces[0])];

        if (used + strlen(piece) + 1 < size) {
            strcpy(out + used, piece);
            used += strlen(piece);
        }
    }

    return used;
}


static void
insert_random_line(size_t line)
{
    char text[MAX_TEXT];

    random_line(text, sizeof text - 2);
    strcat(text, "\n");
    CHECK(buffer_insert_lines(editor.buffer, line, text, strlen(text)) == 0);
}


static void
random_edit(void)
{
    size_t lines = buffer_line_count(editor.buffer);
    size_t line = rnd(lines);
    size_t length = 0;
    char text[MAX_TEXT];
    size_t n;
    size_t offset;

    buffer_line_text(editor.buffer, line, &length);
    offset = rnd(length + 1);
    if (lines < 30) {
        insert_random_line(line);

        return;
    }
    if (lines > 500) {
        CHECK(buffer_delete_lines(editor.buffer, line, 1 + rnd(3)) == 0);

        return;
    }
    switch (rnd(9)) {
    case 0:
    case 1:
    case 2:
        n = random_line(text, 20);
        CHECK(buffer_insert(editor.buffer, line, offset, text, n) == 0);
        break;
    case 3:
        if (length > offset) {
            size_t k = 1 + rnd(length - offset);

            CHECK(buffer_delete(editor.buffer, line, offset, line,
                                offset + k) == 0);
        }
        break;
    case 4:
        CHECK(buffer_split_line(editor.buffer, line, offset) == 0);
        break;
    case 5:
        if (line + 1 < lines) {
            CHECK(buffer_join_lines(editor.buffer, line) == 0);
        }
        break;
    case 6:
        n = random_line(text, sizeof text);
        CHECK(buffer_replace_line(editor.buffer, line, text, n) == 0);
        break;
    case 7:
        CHECK(buffer_delete_lines(editor.buffer, line, 1) == 0);
        break;
    default:
        insert_random_line(line);
        break;
    }
}


static void
test_model(void)
{
    static const char *const languages[] = {
        "c", "python", "shell", "lazarus", "oberon", "ada", "rust",
        "eiffel", "php", "perl", "powershell",
        "batch"
    };
    unsigned long seed;

    for (seed = 1; seed <= 36; seed++) {
        size_t count = sizeof languages / sizeof languages[0];
        const char *language = languages[seed % count];
        const struct language *lang;
        size_t lines;
        size_t step;
        size_t k;

        seed_state = seed * 7919;
        start(language);
        lang = language_named(language);
        load("");
        lines = 150 + rnd(250);
        for (k = 0; k < lines; k++) {
            insert_random_line(buffer_line_count(editor.buffer));
        }
        CHECK(all_agree(lang) != 0);
        for (step = 0; step < 500; step++) {
            int good;

            random_edit();
            good = step % 10 == 9 ? all_agree(lang) :
                some_agree(lang, rnd(5));
            if (good == 0) {
                printf("  (seed %lu step %zu)\n", seed, step);
                CHECK(good != 0);

                break;
            }
        }
        CHECK(all_agree(lang) != 0);
        stop();
    }
}



/* ---- A big buffer: the lines scanned for an edit ---- */

#define BIG_LINES 300000

static unsigned long
scanned(void)
{
    return highlight_scanned(&editor.highlight, entry());
}


/* Ask for the roles of a window of 50 lines from "top"; returns the lines
 * scanned for it. */
static unsigned long
draw_window(size_t top)
{
    unsigned long before = scanned();
    size_t k;

    for (k = 0; k < 50; k++) {
        const unsigned char *roles;

        highlight_line(&editor.highlight, entry(), top + k, &roles);
        CHECK(roles != NULL);
    }

    return scanned() - before;
}


static int
last_line_is(char letter)
{
    char got[MAX_TEXT];
    size_t i;

    cached_letters(BIG_LINES - 1, got, sizeof got);
    for (i = 0; got[i] != '\0'; i++) {
        if (got[i] != letter) {
            return 0;
        }
    }

    return i != 0;
}


static void
test_big(void)
{
    const char line[] = "int f(int x) { return x + 1; }\n";
    char *text = malloc(BIG_LINES * (sizeof line - 1) + 1);
    size_t i;
    unsigned long cost;
    size_t bottom = BIG_LINES - 50;

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    for (i = 0; i < BIG_LINES; i++) {
        memcpy(text + i * (sizeof line - 1), line, sizeof line - 1);
    }
    text[BIG_LINES * (sizeof line - 1)] = '\0';
    start("c");
    highlight_set_limit(&editor.highlight, 0);
    load(text);
    free(text);
    CHECK(buffer_line_count(editor.buffer) == BIG_LINES);

    /* The top of the file is quick, and so is scrolling by a line. */
    CHECK(draw_window(0) <= 100);
    CHECK(draw_window(1) <= 100);

    /* The first jump to the end scans the file once, the second does not. */
    cost = draw_window(bottom);
    CHECK(cost <= BIG_LINES + 200);
    CHECK(draw_window(bottom) <= 200);
    CHECK(draw_window(bottom - 1000) <= 200);

    /* An edit near the end costs the lines from its checkpoint. */
    CHECK(buffer_insert(editor.buffer, BIG_LINES - 10, 0, "x", 1) == 0);
    cost = draw_window(bottom);
    CHECK(cost <= 300);
    CHECK(buffer_insert(editor.buffer, BIG_LINES - 10, 0, "\n", 1) == 0);
    cost = draw_window(bottom);
    CHECK(cost <= 300);
    CHECK(buffer_join_lines(editor.buffer, BIG_LINES - 10) == 0);
    CHECK(draw_window(bottom) <= 300);

    /* An edit near the start which leaves the states alone: the work stops
     * at the first checkpoint after it, also when an edit near the end was
     * made before (the note of the last edited line starts again). */
    CHECK(buffer_insert(editor.buffer, BIG_LINES - 20, 0, "x", 1) == 0);
    CHECK(draw_window(bottom) <= 300);
    CHECK(buffer_insert(editor.buffer, 5, 0, "x", 1) == 0);
    cost = draw_window(bottom);
    CHECK(cost <= 400);
    CHECK(draw_window(0) <= 100);

    /* The same, when a comment opens and closes in the lines of the edit. */
    CHECK(buffer_insert(editor.buffer, 5, 0, "/*", 2) == 0);
    CHECK(buffer_insert(editor.buffer, 10, 0, "*/", 2) == 0);
    cost = draw_window(bottom);
    CHECK(cost <= 600);

    /* A comment which opens and is never closed changes every state. */
    CHECK(buffer_delete(editor.buffer, 10, 0, 10, 2) == 0);
    cost = draw_window(bottom);
    CHECK(cost >= BIG_LINES - 1000 && cost <= BIG_LINES + 200);
    CHECK(last_line_is('c'));
    CHECK(buffer_insert(editor.buffer, 10, 0, "*/", 2) == 0);
    cost = draw_window(bottom);
    CHECK(cost >= BIG_LINES - 1000 && cost <= BIG_LINES + 200);
    CHECK(last_line_is('c') == 0);

    /* An edit near the start which moves the lines drops the checkpoints
     * after it: the next jump to the end scans again, with the right
     * result. */
    CHECK(buffer_split_line(editor.buffer, 100, 3) == 0);
    cost = draw_window(bottom);
    CHECK(cost <= BIG_LINES + 200);
    CHECK(draw_window(bottom) <= 200);
    stop();
}


/* ---- The switch, the limit, the language ---- */

static void
test_switch(void)
{
    const unsigned char *roles;

    start("c");
    load("int x;\n");
    CHECK(highlight_get(&editor.highlight, entry()) != 0);
    CHECK(highlight_active(&editor.highlight, entry()) != 0);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 6);
    CHECK(roles != NULL && roles[0] == LANG_KEYWORD);
    highlight_set(&editor.highlight, entry(), 0);
    CHECK(highlight_get(&editor.highlight, entry()) == 0);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 0);
    CHECK(roles == NULL);
    highlight_set(&editor.highlight, entry(), 1);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 6);
    CHECK(roles != NULL && roles[1] == LANG_KEYWORD);

    /* A line which does not exist has no roles. */
    CHECK(highlight_line(&editor.highlight, entry(), 1, &roles) == 0);
    CHECK(roles == NULL);
    stop();
}


static void
test_limit(void)
{
    const unsigned char *roles;
    char note[HL_NOTICE];

    start("c");
    CHECK(editor.highlight.limit == HL_LIMIT_DEFAULT);
    CHECK(HL_LIMIT_DEFAULT == 4ul * 1024 * 1024);
    load("int x;\nint y;\n");
    CHECK(highlight_take_notice(&editor.highlight, note, sizeof note) == 0);

    /* The text is 14 bytes: a limit of 14 is allowed and 13 is not. */
    highlight_set_limit(&editor.highlight, 14);
    CHECK(highlight_active(&editor.highlight, entry()) != 0);
    highlight_set_limit(&editor.highlight, 13);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 0);
    CHECK(roles == NULL);

    /* The notice is made once, not at every draw. */
    CHECK(highlight_take_notice(&editor.highlight, note, sizeof note) != 0);
    CHECK(strstr(note, "13") != NULL && strstr(note, "untitled") != NULL);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 0);
    CHECK(highlight_take_notice(&editor.highlight, note, sizeof note) == 0);

    /* No limit, and then the limit again: another notice. */
    highlight_set_limit(&editor.highlight, 0);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 6);
    CHECK(roles != NULL);
    highlight_set_limit(&editor.highlight, 5);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    CHECK(highlight_take_notice(&editor.highlight, note, sizeof note) != 0);

    /* The text which shrinks below the limit is colored again. */
    highlight_set_limit(&editor.highlight, 8);
    CHECK(buffer_delete_lines(editor.buffer, 1, 1) == 0);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 6);
    CHECK(roles != NULL);

    /* The default limit: a text of 4 MiB and one byte has no colors. */
    highlight_set_limit(&editor.highlight, HL_LIMIT_DEFAULT);
    {
        size_t size = HL_LIMIT_DEFAULT + 1;
        char *big = malloc(size);

        CHECK(big != NULL);
        if (big != NULL) {
            memset(big, 'x', size);
            CHECK(buffer_load_bytes(editor.buffer, big, size) == 0);
            CHECK(highlight_active(&editor.highlight, entry()) == 0);
            CHECK(buffer_delete(editor.buffer, 0, 0, 0, 1) == 0);
            CHECK(highlight_active(&editor.highlight, entry()) != 0);
            free(big);
        }
    }
    stop();
}


static void
test_language(void)
{
    char message[256];
    const struct language *lang;

    start("");
    load("x = 1\n");

    /* A new buffer has no file name: no language. */
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    file_set_path(&editor.file, "/tmp/some/name.py", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "python") == 0);
    file_set_path(&editor.file, "/tmp/some/name.c", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "c") == 0);
    file_set_path(&editor.file, "/tmp/some/name.json", message,
                  sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "json") == 0);
    file_set_path(&editor.file, "/tmp/some/name.sh", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "shell") == 0);

    /* D has colors, but a file of dependencies (what gcc -MD writes) under
     * the name of a D file has none, until the language is chosen. */
    load("module a;\n");
    file_set_path(&editor.file, "/tmp/some/name.d", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "d") == 0);
    load("name.o: name.c /usr/include/stdio.h \\\n  name.h\n");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    highlight_choose(&editor.highlight, entry(), "d");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "d") == 0);
    highlight_choose(&editor.highlight, entry(), "");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    load("// x\nname.o: name.c\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "d") == 0);
    load("x = 1\n");

    /* The extension pl is Perl, unless the first line is Prolog (C156). */
    file_set_path(&editor.file, "/tmp/some/name.pl", message, sizeof message);
    load(":- use_module(library(lists)).\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "prolog") == 0);
    load("% a comment\nuse strict;\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "prolog") == 0);
    load("use strict;\n:- x.\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "perl") == 0);
    load("#!/usr/bin/swipl\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "prolog") == 0);
    file_set_path(&editor.file, "/tmp/some/name.P", message, sizeof message);
    load("program x;\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "pascal") == 0);
    load("foo(X) :- bar(X).\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "prolog") == 0);
    file_set_path(&editor.file, "/tmp/some/name.pro", message,
                  sizeof message);
    load("x = 1\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "prolog") == 0);
    /* PL/I has colors by the extension, in any case. */
    load("x = 1;\n");
    file_set_path(&editor.file, "/tmp/some/name.PLI", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "pl1") == 0);
    file_set_path(&editor.file, "/tmp/some/name.plx", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "pl1") == 0);
    /* SystemC is C++ with the include of its header in the first lines. */
    load("#include <systemc>\nint x;\n");
    file_set_path(&editor.file, "/tmp/some/name.cpp", message,
                  sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "systemc") == 0);
    file_set_path(&editor.file, "/tmp/some/name.h", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "systemc") == 0);
    load("#include <stdio.h>\nint x;\n");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "c") == 0);
    highlight_choose(&editor.highlight, entry(), "systemc");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "systemc") == 0);
    highlight_choose(&editor.highlight, entry(), "");
    /* Forth has colors, but a file of F# under the name of a Forth file has
     * none, until the language is chosen. */
    load("\\ a comment\n: f ;\n");
    file_set_path(&editor.file, "/tmp/some/name.fs", message, sizeof message);
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "forth") == 0);
    load("module Main\nlet x = 1\n");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    highlight_choose(&editor.highlight, entry(), "forth");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "forth") == 0);
    highlight_choose(&editor.highlight, entry(), "");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    load("x = 1\n");

    /* The text language and an unknown extension have no colors. */
    file_set_path(&editor.file, "/tmp/some/name.txt", message,
                  sizeof message);
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    file_set_path(&editor.file, "/tmp/some/name.zzz", message,
                  sizeof message);
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);

    /* A chosen language wins, and "" goes back to the file name. */
    highlight_choose(&editor.highlight, entry(), "python");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "python") == 0);
    highlight_choose(&editor.highlight, entry(), "text");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    highlight_choose(&editor.highlight, entry(), "nonesuch");
    CHECK(highlight_language(&editor.highlight, entry()) == NULL);
    file_set_path(&editor.file, "/tmp/some/name.c", message, sizeof message);
    highlight_choose(&editor.highlight, entry(), "");
    lang = highlight_language(&editor.highlight, entry());
    CHECK(lang != NULL && strcmp(lang->name, "c") == 0);

    /* The language changes the roles at once: # is a comment in python. */
    load("# x\n");
    {
        const unsigned char *roles;

        highlight_choose(&editor.highlight, entry(), "python");
        CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 3);
        CHECK(roles != NULL && roles[0] == LANG_COMMENT);
        highlight_choose(&editor.highlight, entry(), "c");
        CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 3);
        CHECK(roles != NULL && roles[0] == LANG_PREPROCESSOR);
    }
    stop();
}


/* A buffer which is not the current one has its own colors, and the other
 * observers keep working. */
static void
test_buffers(void)
{
    struct bufent *other;
    const unsigned char *roles;
    size_t line = 0;
    size_t column = 0;

    start("c");
    load("int x;\n");
    other = bufferlist_add(&editor.buffers, "other", 0);
    CHECK(other != NULL);
    if (other == NULL) {
        stop();

        return;
    }
    CHECK(buffer_load_bytes(other->buffer, "def x:\n", 7) == 0);
    highlight_choose(&editor.highlight, other, "python");
    CHECK(highlight_line(&editor.highlight, other, 0, &roles) == 6);
    CHECK(roles != NULL && roles[0] == LANG_KEYWORD);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 6);
    CHECK(roles != NULL && roles[0] == LANG_KEYWORD);

    /* The marks hub still hears the changes of the buffer. */
    CHECK(editor_command(&editor, "right") == 0);
    CHECK(editor_command(&editor, "mark 1") == 0);
    CHECK(marks_anchor(&editor.marks.marks, &line, &column) == 0);
    CHECK(line == 0 && column == 1);
    CHECK(buffer_insert(editor.buffer, 0, 0, "zz", 2) == 0);
    CHECK(marks_anchor(&editor.marks.marks, &line, &column) == 0);
    CHECK(line == 0 && column == 3);
    CHECK(highlight_line(&editor.highlight, entry(), 0, &roles) == 8);

    /* Taking a buffer away frees its cache with it. */
    CHECK(windows_delete_buffer(&editor.windows, other) != NULL);
    stop();
}


/* ---- The key Alt-V ---- */

static void
test_key(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char path[PATH_MAX];

    CHECK(editor_init(&editor, 80, 25) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    snprintf(path, sizeof path, "/tmp/x.c");
    file_set_path(&editor.file, path, message, sizeof message);
    load("int x;\n");
    CHECK(highlight_active(&editor.highlight, entry()) != 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(highlight_active(&editor.highlight, entry()) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting off.");
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(highlight_active(&editor.highlight, entry()) != 0);
    CHECK_TEXT(editor.message, "Syntax highlighting on.");

    /* On, but nothing to show: the message says why. */
    highlight_set_limit(&editor.highlight, 3);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(strstr(editor.message, "above 3 bytes") != NULL);
    highlight_set_limit(&editor.highlight, 0);

    /* The key follows the switch: from on, but nothing shown, it says off and
     * the switch is off; the next press says on, but again. */
    highlight_set_limit(&editor.highlight, 3);
    CHECK(highlight_get(&editor.highlight, entry()) != 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting off.");
    CHECK(highlight_get(&editor.highlight, entry()) == 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(highlight_get(&editor.highlight, entry()) != 0);
    CHECK(strstr(editor.message, "above 3 bytes") != NULL);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting off.");
    highlight_set_limit(&editor.highlight, 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting on.");
    CHECK(editor_command(&editor, "set_language \"text\"") == 0);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting off.");
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK(strstr(editor.message, "no language") != NULL);
    CHECK(editor_key(&editor, "Alt-v", "", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, "Syntax highlighting off.");
    stop();
}


int
main(void)
{
    test_table();
    test_jp4nt();
    test_places();
    test_lines();
    test_memo();
    test_stale_states();
    test_model();
    test_big();
    test_switch();
    test_limit();
    test_language();
    test_buffers();
    test_key();
    if (failures != 0) {
        printf("test_highlight: %d failures\n", failures);

        return 1;
    }
    printf("test_highlight: all checks passed\n");

    return 0;
}
