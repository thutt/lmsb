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
 * Test of the symbol list in macros (macros/routine_scan.cb): the rules of
 * fifteen languages on sample code, the masks of comments and strings, the
 * text of a file of rules (what is read, what is wrong, the limits), the
 * cache of the list of a buffer, the scan in steps and a big buffer.  The
 * files are opened through the engine of an editor, as the command line
 * does; no display is needed, nothing waits and nothing depends on the
 * clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "macro_config.h"
#include "session_helpers.h"

#include <inttypes.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];
static char work[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static char text_result[8192];
static int64_t int_result;

static const char helper_module[] =
    "module rt {\n"
    "    string describe(string language)\n"
    "    {\n"
    "        list found;\n"
    "        string out;\n"
    "        string piece;\n"
    "        int n;\n"
    "        int at;\n"
    "        n = routine_scan::scan(language);\n"
    "        if (n < 0) {\n"
    "            return \"-1\";\n"
    "        }\n"
    "        found = routine_scan::items();\n"
    "        out = \"\";\n"
    "        at = 1;\n"
    "        while (at <= n) {\n"
    "            sprintf(piece, \"%s %s %d\", list_get(found, at * 3 - 2),\n"
    "                    list_get(found, at * 3 - 1),\n"
    "                    list_get(found, at * 3));\n"
    "            if (at > 1) {\n"
    "                out = out + \";\";\n"
    "            }\n"
    "            out = out + piece;\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return out;\n"
    "    }\n"
    "    bool language(string name)\n"
    "    {\n"
    "        return set_language(name);\n"
    "    }\n"
    "    int count(string language)\n"
    "    {\n"
    "        return routine_scan::scan(language);\n"
    "    }\n"
    "    int steps(string language)\n"
    "    {\n"
    "        int n;\n"
    "        int r;\n"
    "        n = 0;\n"
    "        r = 1;\n"
    "        while (r == 1 && n < 100000) {\n"
    "            r = routine_scan::step(language);\n"
    "            n = n + 1;\n"
    "        }\n"
    "        if (r < 0) {\n"
    "            return -1;\n"
    "        }\n"
    "        return n;\n"
    "    }\n"
    "    int one_step(string language)\n"
    "    {\n"
    "        return routine_scan::step(language);\n"
    "    }\n"
    "    string problem(string language)\n"
    "    {\n"
    "        return routine_scan::problem(language);\n"
    "    }\n"
    "    void reset(void)\n"
    "    {\n"
    "        routine_scan::reset();\n"
    "    }\n"
    "    int started(void)\n"
    "    {\n"
    "        return routine_scan::started();\n"
    "    }\n"
    "    string rows(string language, int first, int count, string name)\n"
    "    {\n"
    "        string text;\n"
    "        text = routine_scan::rows(language, first, count, name);\n"
    "        sprintf(text, \"%s|%d\", text, routine_scan::rows_got());\n"
    "        return text;\n"
    "    }\n"
    "    int milliseconds(void)\n"
    "    {\n"
    "        int h;\n"
    "        int m;\n"
    "        int s;\n"
    "        int hs;\n"
    "        time(h, m, s, hs);\n"
    "        return ((h * 60 + m) * 60 + s) * 1000 + hs * 10;\n"
    "    }\n"
    "    int by_macro(void)\n"
    "    {\n"
    "        list lines;\n"
    "        list caps;\n"
    "        int at;\n"
    "        int n;\n"
    "        int found;\n"
    "        int total;\n"
    "        total = buffer_line_count();\n"
    "        at = 1;\n"
    "        found = 0;\n"
    "        while (at <= total) {\n"
    "            n = buffer_get_lines(at, 500, lines);\n"
    "            if (n == 0) {\n"
    "                break;\n"
    "            }\n"
    "            n = 1;\n"
    "            while (n <= list_count(lines)) {\n"
    "                if (string_match(list_get(lines, n),\n"
    "                                 \"^\\\\s*def\\\\s+(\\\\w+)\",\n"
    "                                 1, 1, caps) != 0) {\n"
    "                    found = found + 1;\n"
    "                } else if (string_match(list_get(lines, n),\n"
    "                                        \"^\\\\s*class\\\\s+(\\\\w+)\",\n"
    "                                        1, 1, caps) != 0) {\n"
    "                    found = found + 1;\n"
    "                }\n"
    "                n = n + 1;\n"
    "            }\n"
    "            at = at + 500;\n"
    "        }\n"
    "        return found;\n"
    "    }\n"
    "    string notes(void)\n"
    "    {\n"
    "        string text;\n"
    "        if (language_notes(text)) {\n"
    "            return text;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "}\n";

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
      "type ns 1;type Foo 2;function Foo 5;function bar 9;function one 16;"
      "function Foo::bar2 20;function Foo::Foo 27;function f 31;"
      "function Foo::name 35;function Foo::~Foo 36;function g 38;"
      "function h 41" },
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
      "procedure Hidden 2;procedure Fast 3;procedure Meth 5;"
      "procedure Plain 6" },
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
      "module demo 1;pred f 2;pred g 6;dcg greet 7;pred f 9" },
    /* The macro language (C210): the module first and its macros after it
     * in the order of the file, with the module name as a prefix; a static
     * macro has its own kind; the braces of a body, a call and a variable
     * of the module are no macros; the brace of a module or of a macro may
     * stand on the next line. */
    { "cb",
      "// A line with the word module in a comment.\n"
      "module alpha {\n"
      "    int total;\n"
      "    int add(int a, int b)\n"
      "    {\n"
      "        if (a > 0) {\n"
      "            helper(a);\n"
      "        }\n"
      "        return a + b;\n"
      "    }\n"
      "    static void note(string s)\n"
      "    {\n"
      "        while (s != \"\") {\n"
      "            message(s);\n"
      "        }\n"
      "    }\n"
      "}\n"
      "\n"
      "module beta\n"
      "{\n"
      "    string name(void)\n"
      "    {\n"
      "        return name2(1);\n"
      "    }\n"
      "}\n"
      "}\n",
      "module alpha 2;macro alpha::add 4;static alpha::note 11;"
      "module beta 19;macro beta::name 21" }
};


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
      "class Acc 1", "" },
    { "cb",
      "/*\n"
      "module ghost {\n"
      "int hidden(int a)\n"
      "*/\n"
      "module real {\n"
      "    // module shadow { int unseen(void)\n"
      "    int shown(int a)\n"
      "    {\n"
      "        return a;\n"
      "    }\n"
      "}\n",
      "module real 5;macro real::shown 7", "ghost" }
};



static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    int_result = RESULT_IS_NUMBER(result) ? result.i : 0;
    snprintf(text_result, sizeof text_result, "%s",
             result.type == MACRO_STRING ? result.s : "");
    macro_value_clear(&result);

    return status;
}


/* Run a command which gives a string, and compare it. */
static void
says(const char *command, const char *expected)
{
    if (run(command) == 0 && strcmp(text_result, expected) != 0) {
        printf("FAILED: %s: got \"%s\", wanted \"%s\"\n", command,
               text_result, expected);
        failures++;
    }
}


/* Run a command which gives a number, and compare it. */
static void
counts(const char *command, int64_t expected)
{
    if (run(command) == 0 && int_result != expected) {
        printf("FAILED: %s: got %" PRId64 ", wanted %" PRId64 "\n", command,
               int_result, expected);
        failures++;
    }
}


static void
setup(void)
{
    char path[PATH_MAX];
    struct macro_error error;

    CHECK(helper_make_root(root, sizeof root, "routscan") == 0);
    helper_path(root, "macros", path, sizeof path);
    CHECK(mkdir(path, 0700) == 0);
    helper_path(root, "macros/lang", path, sizeof path);
    CHECK(mkdir(path, 0700) == 0);
    helper_path(root, "work", work, sizeof work);
    CHECK(mkdir(work, 0700) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    helper_path(root, "macros", dirs[1], sizeof dirs[1]);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(macro_load_string(editor.engine, "rt.cb", helper_module,
                            strlen(helper_module), &error) == 0);
}


static void
teardown(void)
{
    editor_free(&editor);
    helper_remove_tree(root);
}


/* A file of rules of a language of the test. */
static void
make_rules(const char *language, const char *text)
{
    char path[PATH_MAX];
    char name[PATH_MAX];

    snprintf(name, sizeof name, "macros/lang/%s.routines", language);
    helper_path(root, name, path, sizeof path);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


/* Open a file with the text in the work directory as the command line does. */
static void
open_text(const char *name, const char *text)
{
    char path[PATH_MAX];
    char message[PATH_MAX + 100];
    enum files_status status;

    helper_path(work, name, path, sizeof path);
    CHECK(helper_put(path, text, strlen(text)) == 0);
    status = editor_open(&editor, path, message, sizeof message);
    CHECK(status == FILES_OK || status == FILES_NEW);
}


static void
test_samples(void)
{
    size_t i;

    setup();
    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        char name[64];
        char command[128];

        /* The rules of the sample read the buffer of the language "text":
         * there is no analysis, so no mask. */
        snprintf(name, sizeof name, "sample%zu.txt", i);
        open_text(name, samples[i].text);
        snprintf(command, sizeof command, "rt::describe \"%s\"",
                 samples[i].language);
        if (run(command) == 0 &&
            strcmp(text_result, samples[i].expected) != 0) {
            printf("language %s: got \"%s\"\n", samples[i].language,
                   text_result);
        }
        CHECK_TEXT(text_result, samples[i].expected);
    }
    teardown();
}


/* The rules read the line without its comments and strings (the roles of the
 * language of the buffer): a definition in POD, in a here document or a
 * multi-line string is not listed; in a buffer of another language, which has
 * no roles of this one, it is. */
static void
test_masks(void)
{
    size_t i;

    setup();
    for (i = 0; i < sizeof mask_cases / sizeof mask_cases[0]; i++) {
        const struct mask_case *c = &mask_cases[i];
        char name[64];
        char command[128];

        /* The same text in a buffer of the language text: no roles. */
        snprintf(name, sizeof name, "leak%zu.txt", i);
        open_text(name, c->text);
        snprintf(command, sizeof command, "rt::describe \"%s\"",
                 c->language);
        if (run(command) == 0) {
            CHECK(strstr(text_result, c->leak) != NULL);
        }

        /* Chosen as the language of the buffer, it has them. */
        snprintf(command, sizeof command, "rt::language \"%s\"",
                 c->language);
        run(command);
        snprintf(command, sizeof command, "rt::describe \"%s\"",
                 c->language);
        if (run(command) == 0 && strcmp(text_result, c->expected) != 0) {
            printf("language %s: got \"%s\"\n", c->language, text_result);
        }
        CHECK_TEXT(text_result, c->expected);
    }
    teardown();
}


/* The text of a file of rules. */
static void
test_rules_text(void)
{
    char text[2048];
    char line[1200];
    size_t used = 0;
    size_t i;

    setup();
    open_text("plain.txt", "abc\nbword\ncx\nCx\nzzz\n");

    /* The lines which go on are joined without a blank; "three" ignores the
     * case, "one" does not. */
    make_rules("rgood", "# A comment.\n\nrule one ^a(\\w+)\n"
               "rule two ^b \\\n    (\\w+)\nfold true\nrule three ^C(x)\n");
    says("rt::describe \"rgood\"",
         "one bc 1;two word 2;three x 3;three x 4");
    says("rt::problem \"rgood\"", "");

    /* A line which two rules match gives one entry: the first rule wins. */
    make_rules("rfirst", "rule first ^(a\\w*)\nrule second ^(\\w+)\n");
    open_text("two.txt", "abc\nxyz\n");
    says("rt::describe \"rfirst\"", "first abc 1;second xyz 2");

    /* Bad lines are described (the first one) and the good ones stay. */
    make_rules("rbad", "rule only\nrule k (unclosed\nrule k nogroup\n"
               "fold maybe\nnonsense\nrule ok ^(z)\n");
    open_text("z.txt", "z\n");
    says("rt::describe \"rbad\"", "ok z 1");
    run("rt::problem \"rbad\"");
    CHECK(strncmp(text_result, "line 1: the expression is missing", 33) == 0);
    CHECK(strstr(text_result, "line 2") == NULL);
    says("rt::notes", "rbad.routines: line 1: the expression is missing\n");

    /* The lines of the scope and the mask, and what is wrong in them. */
    make_rules("rscope", "mask comment string\ncontainer type class\n"
               "outside-bodies fn\nmask none\nmask words\n"
               "join-same maybe\njoin-same true\n");
    run("rt::problem \"rscope\"");
    CHECK(strncmp(text_result, "line 5: mask is", 15) == 0);
    make_rules("rjoin", "join-same maybe\n");
    run("rt::problem \"rjoin\"");
    CHECK(strncmp(text_result, "line 1: join-same is", 20) == 0);

    /* Too many rules, a kind which is too long, a line which is too long. */
    for (i = 0; i < 34; i++) {
        used += conv_size(snprintf(text + used, sizeof text - used,
                                   "rule k ^(a)\n"));
    }
    make_rules("rmany", text);
    open_text("a.txt", "a\n");
    says("rt::describe \"rmany\"", "k a 1");
    run("rt::problem \"rmany\"");
    CHECK(strstr(text_result, "too many") != NULL);
    make_rules("rkind", "rule aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa ^(a)\n");
    run("rt::problem \"rkind\"");
    CHECK(strstr(text_result, "too long") != NULL);
    memset(line, 'a', sizeof line - 1);
    line[sizeof line - 1] = '\0';
    make_rules("rlong", line);
    run("rt::problem \"rlong\"");
    CHECK(strstr(text_result, "too long") != NULL);

    /* A name which is cut, and an empty group which gives nothing. */
    make_rules("rcut", "rule n ^(\\w+)\n");
    memset(line, 'n', 299);
    line[299] = '\0';
    open_text("long.txt", line);
    run("rt::describe \"rcut\"");
    CHECK(strlen(text_result) == strlen("n ") + 119 + strlen(" 1"));
    make_rules("rempty", "rule e ^x(y*)z\n");
    open_text("empty.txt", "xz\nxyz\n");
    says("rt::describe \"rempty\"", "e y 2");

    /* No file for the language (the routine words of the buffer give none
     * for the language text); a language with a slash is refused. */
    says("rt::describe \"nonesuch\"", "");
    says("rt::describe \"../x\"", "");
    says("rt::describe \"\"", "");
    teardown();
}


/* The list of a buffer is kept until the buffer changes, and the list of
 * another buffer takes its place. */
static void
test_cache(void)
{
    setup();
    open_text("a.py", "def a():\n    pass\ndef b():\n    pass\n");
    run("rt::language \"python\"");
    counts("rt::count \"python\"", 2);
    counts("rt::started", 1);
    counts("rt::count \"python\"", 2);
    counts("rt::started", 1);

    /* A change of the buffer scans again; so does another buffer. */
    run("goto_line 3");
    run("insert \"def c():\\n\"");
    counts("rt::count \"python\"", 3);
    counts("rt::started", 2);
    open_text("b.py", "def only():\n    pass\n");
    run("rt::language \"python\"");
    counts("rt::count \"python\"", 1);
    counts("rt::started", 3);
    counts("rt::count \"python\"", 1);
    counts("rt::started", 3);

    /* A change which does not alter the text still counts as a change. */
    run("insert \"x\"");
    run("backspace");
    counts("rt::count \"python\"", 1);
    counts("rt::started", 4);

    /* The lines of a list. */
    says("rt::rows \"python\" 1 5 \"\"", "def        only  (line 1)|1");
    says("rt::rows \"python\" 1 5 \"b.py\"", "def        only  (b.py:1)|1");
    says("rt::rows \"python\" 2 5 \"\"", "|0");
    teardown();
}


/* The scan in steps: with no time left in a slice each call reads a few
 * lines; the steps give the list of a whole scan, and a change of the buffer
 * starts it again. */
static void
test_steps(void)
{
    char *text = malloc(3000 * 40);
    size_t used = 0;
    size_t i;
    char whole[16384];

    CHECK(text != NULL);
    setup();
    for (i = 0; i < 1000; i++) {
        used += conv_size(sprintf(text + used, "def f%zu():\n    pass\n\n",
                                  i));
    }
    open_text("many.py", text);
    free(text);
    run("rt::language \"python\"");
    counts("rt::count \"python\"", 1000);
    run("rt::describe \"python\"");
    snprintf(whole, sizeof whole, "%s", text_result);
    counts("rt::started", 1);

    /* Make the buffer different, and read it in steps. */
    run("insert \"\\n\"");
    run("backspace");
    run("rt::steps \"python\"");
    CHECK(int_result >= 3000 / 16);
    counts("rt::started", 2);
    run("rt::describe \"python\"");
    CHECK_TEXT(text_result, whole);
    counts("rt::started", 2);
    counts("rt::one_step \"python\"", 0);

    /* A change in the middle of a scan starts it again. */
    run("goto_line 1");
    run("insert \"def first():\\n    pass\\n\"");
    counts("rt::one_step \"python\"", 1);
    counts("rt::one_step \"python\"", 1);
    run("goto_line 1");
    run("insert \"def second():\\n    pass\\n\"");
    run("rt::steps \"python\"");
    counts("rt::count \"python\"", 1002);
    run("rt::describe \"python\"");
    CHECK(strncmp(text_result, "def second 1;", 13) == 0);
    teardown();
}


/* A buffer of twenty thousand lines. */
static void
test_large(void)
{
    size_t lines = 20000;
    size_t i;
    char *text = malloc(lines * 40);
    size_t used = 0;

    CHECK(text != NULL);
    for (i = 0; i < lines; i++) {
        used += conv_size(sprintf(text + used, "%s\n",
                                  i % 4 == 0 ? "def f():" : "    pass"));
    }
    setup();
    open_text("large.py", text);
    free(text);
    run("rt::language \"python\"");
    counts("rt::count \"python\"", conv_i64(lines / 4));
    counts("rt::count \"python\"", conv_i64(lines / 4));
    counts("rt::started", 1);
    teardown();
}


/* How much faster the match of the rules in C is than a macro which reads the
 * lines in chunks and matches two of the rules with string_match: the reason
 * why the match stays a primitive (docs/DECISIONS.txt). */
static void
test_speed(void)
{
    size_t lines = 20000;
    size_t i;
    char *text = malloc(lines * 40);
    size_t used = 0;
    int64_t by_c;
    int64_t by_macro;
    int64_t start;

    CHECK(text != NULL);
    for (i = 0; i < lines; i++) {
        used += conv_size(sprintf(text + used, "%s\n",
                                  i % 4 == 0 ? "def f():" : "    pass"));
    }
    setup();
    open_text("speed.py", text);
    free(text);
    run("rt::language \"python\"");
    counts("rt::count \"python\"", conv_i64(lines / 4));
    run("rt::milliseconds");
    start = int_result;
    counts("rt::count \"python\"", conv_i64(lines / 4));
    run("insert \"x\"");
    run("rt::milliseconds");
    start = int_result;
    counts("rt::count \"python\"", conv_i64(lines / 4 - 1));
    run("rt::milliseconds");
    by_c = int_result - start;
    run("rt::milliseconds");
    start = int_result;
    counts("rt::by_macro", conv_i64(lines / 4 - 1));
    run("rt::milliseconds");
    by_macro = int_result - start;
    printf("MEASURE %zu lines: the module with the C match %" PRId64
           " ms, a macro with string_match %" PRId64 " ms\n", lines, by_c,
           by_macro);
    teardown();
}


/* The less common paths of the rules and of the scan (item C212): a file of
 * rules with CR LF line ends and a last line which goes on, the mask of
 * characters, too long or too many kinds, the rules which the scanner
 * dropped and which are read again, a buffer with no language, and the
 * lines of a list outside its range. */
static void
test_edges(void)
{
    char text[256];
    char name[32];
    int i;

    setup();
    open_text("edge.txt", "a1\nb2\nc3\n");
    make_rules("rcr", "rule one ^(a\\w)\r\nrule two ^(b\\w)\r\n"
               "mask character\r\nrule three ^(c\\w) \\");
    says("rt::describe \"rcr\"", "one a1 1;two b2 2;three c3 3");
    says("rt::problem \"rcr\"", "");

    /* A kind which is too long, and too many kinds. */
    make_rules("rkinds", "container aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
               "rule one ^(a\\w)\n");
    run("rt::problem \"rkinds\"");
    CHECK(strstr(text_result, "a kind is too long or too many") != NULL);
    make_rules("rmanykinds", "container k1 k2 k3 k4 k5 k6 k7 k8 k9\n"
               "outside-bodies o1 o2 o3 o4 o5 o6 o7 o8 o9\n");
    run("rt::problem \"rmanykinds\"");
    CHECK(strstr(text_result, "line 1: a kind is too long or too many") !=
          NULL);

    /* The rules are forgotten, and read again at the next scan. */
    run("rt::reset");
    says("rt::describe \"rcr\"", "one a1 1;two b2 2;three c3 3");

    /* More sets of rules than the scanner keeps: the first ones are dropped
     * and the macro reads them again, with and without join-same. */
    make_rules("rjoin0", "join-same true\nrule k ^(\\w)\\w\n");
    make_rules("rplain0", "rule k ^(\\w)\\w\n");
    says("rt::describe \"rplain0\"", "k a 1;k b 2;k c 3");
    says("rt::describe \"rjoin0\"", "k a 1;k b 2;k c 3");
    for (i = 0; i < 66; i++) {
        snprintf(name, sizeof name, "rfill%d", i);
        snprintf(text, sizeof text, "rule k ^(\\w)\\w\n");
        make_rules(name, text);
        snprintf(text, sizeof text, "rt::describe \"%s\"", name);
        run(text);
    }
    says("rt::describe \"rplain0\"", "k a 1;k b 2;k c 3");
    says("rt::describe \"rjoin0\"", "k a 1;k b 2;k c 3");

    /* A buffer with no language (the macro path has no data of languages)
     * and a language with no rules: no way to read it, for the whole scan
     * and for a step. */
    editor_set_dirs(&editor, &dirs[1], 1);
    open_text("nolanguage.zzqq", "a1\n");
    says("rt::describe \"nonesuch\"", "-1");
    counts("rt::one_step \"nonesuch\"", -1);
    counts("rt::steps \"nonesuch\"", -1);

    /* A list which is asked for from line zero or with a negative count
     * is empty, and says that it is not a list. */
    says("rt::rows \"rcr\" 0 5 \"\"", "|-1");
    says("rt::rows \"rcr\" 1 -1 \"\"", "|-1");
    teardown();
}


int
main(void)
{
    test_samples();
    test_masks();
    test_rules_text();
    test_edges();
    test_cache();
    test_steps();
    test_large();
    test_speed();
    if (failures != 0) {
        printf("test_routine_scan: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_routine_scan: all checks passed\n");

    return 0;
}
