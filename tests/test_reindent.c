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
 * Test of the indent of whole files.  For each language with block
 * structure there is a sample program which is well indented by the rules of
 * its language.  Property 1: indenting every line of a well indented file
 * changes nothing.  Property 2 (for the languages whose rules can tell the
 * end of every block from the text): taking the indent away and indenting
 * again gives the sample back.  Also the parameter indent-width, the key
 * which indents the marked lines or the cursor line, and the key which
 * pastes and indents.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "lang.h"
#include "conv.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

struct sample {
    const char *language;
    int restorable;     /* The rules can find the indent from the text. */
                        /* Zero: the end of a block is not in the text, so
                         * only the lines which the rules can find are
                         * indented (see derivable). */
    const char *text;
};

static const struct sample samples[] = {
    { "c", 1,
      "#include <stdio.h>\n"
      "\n"
      "struct point {\n"
      "   int x;\n"
      "   int y;\n"
      "};\n"
      "\n"
      "static int\n"
      "sum(const struct point *p, int n)\n"
      "{\n"
      "   int total = 0;\n"
      "   int i;\n"
      "\n"
      "   for (i = 0; i < n; i++) {\n"
      "      if (p[i].x < 0) {\n"
      "         continue;\n"
      "         }\n"
      "      total += p[i].x +\n"
      "         p[i].y;\n"
      "      }\n"
      "   switch (total) {\n"
      "      case 0:\n"
      "         return -1;\n"
      "      default:\n"
      "         break;\n"
      "      }\n"
      "   if (total > 100)\n"
      "      total = 100;\n"
      "   else\n"
      "      total++;\n"
      "   return total;\n"
      "}\n" },
    { "python", 0,
      "import os\n"
      "\n"
      "\n"
      "def walk(path, depth):\n"
      "    \"\"\"Visit a tree.\"\"\"\n"
      "    result = []\n"
      "    for name in sorted(os.listdir(path)):\n"
      "        full = os.path.join(path, name)\n"
      "        if os.path.isdir(full):\n"
      "            if depth > 0:\n"
      "                result += walk(full, depth - 1)\n"
      "            else:\n"
      "                result.append(full)\n"
      "        elif name.endswith(\".py\"):\n"
      "            result.append(full)\n"
      "        else:\n"
      "            pass\n"
      "    return result\n"
      "\n"
      "\n"
      "class Tree:\n"
      "    def __init__(self, root):\n"
      "        self.root = root\n"
      "        return None\n"
      "\n"
      "    def show(self):\n"
      "        try:\n"
      "            print(walk(self.root, 3))\n"
      "        except OSError:\n"
      "            print(\"failed\")\n"
      "        finally:\n"
      "            print(\"done\")\n"
      "        return None\n" },
    { "shell", 1,
      "#!/bin/sh\n"
      "\n"
      "usage()\n"
      "{\n"
      "    echo \"usage: $0 file\"\n"
      "    exit 1\n"
      "}\n"
      "\n"
      "for f in \"${@}\"; do\n"
      "    if [ -f \"${f}\" ]; then\n"
      "        case \"${f}\" in\n"
      "            *.c)\n"
      "                echo c\n"
      "                ;;\n"
      "            *)\n"
      "                echo other\n"
      "                ;;\n"
      "        esac\n"
      "    else\n"
      "        usage\n"
      "    fi\n"
      "done\n" },
    { "rust", 1,
      "use std::fmt;\n"
      "\n"
      "struct Point {\n"
      "    x: i32,\n"
      "    y: i32,\n"
      "}\n"
      "\n"
      "impl Point {\n"
      "    fn new(x: i32, y: i32) -> Point {\n"
      "        Point { x, y }\n"
      "    }\n"
      "\n"
      "    fn norm(&self) -> i32 {\n"
      "        match self.x {\n"
      "            0 => 0,\n"
      "            n => {\n"
      "                let m = n * 2;\n"
      "                m\n"
      "            }\n"
      "        }\n"
      "    }\n"
      "}\n" },
    { "go", 1,
      "package main\n"
      "\n"
      "import \"fmt\"\n"
      "\n"
      "func total(xs []int) int {\n"
      "\tsum := 0\n"
      "\tfor _, x := range xs {\n"
      "\t\tif x > 0 {\n"
      "\t\t\tsum += x\n"
      "\t\t} else {\n"
      "\t\t\tsum -= x\n"
      "\t\t}\n"
      "\t}\n"
      "\tfmt.Println(sum)\n"
      "\treturn sum\n"
      "}\n" },
    { "java", 1,
      "public class Counter {\n"
      "    private int count;\n"
      "\n"
      "    public int next() {\n"
      "        if (count > 100) {\n"
      "            throw new IllegalStateException(\"full\");\n"
      "        }\n"
      "        count++;\n"
      "        return count;\n"
      "    }\n"
      "\n"
      "    public static void main(String[] args) {\n"
      "        Counter c = new Counter();\n"
      "        while (c.next() < 3) {\n"
      "            System.out.println(c.count);\n"
      "        }\n"
      "    }\n"
      "}\n" },
    { "javascript", 1,
      "function add(list, item) {\n"
      "    const next = list.map((x) => {\n"
      "        return x + 1;\n"
      "    });\n"
      "    if (item === undefined) {\n"
      "        return next;\n"
      "    } else {\n"
      "        next.push(item);\n"
      "    }\n"
      "    return next;\n"
      "}\n" },
    { "json", 1,
      "{\n"
      "  \"name\": \"demo\",\n"
      "  \"list\": [\n"
      "    1,\n"
      "    2\n"
      "  ],\n"
      "  \"inner\": {\n"
      "    \"a\": true\n"
      "  }\n"
      "}\n" },
    { "xml", 1,
      "<?xml version=\"1.0\"?>\n"
      "<root>\n"
      "  <item id=\"1\">\n"
      "    <name>one</name>\n"
      "  </item>\n"
      "  <empty/>\n"
      "</root>\n" },
    { "html", 1,
      "<html>\n"
      "  <body>\n"
      "    <p>text</p>\n"
      "    <ul>\n"
      "      <li>one</li>\n"
      "    </ul>\n"
      "  </body>\n"
      "</html>\n" },
    { "pascal", 1,
      "program demo;\n"
      "\n"
      "  var\n"
      "    i: integer;\n"
      "\n"
      "  procedure show(n: integer);\n"
      "    begin\n"
      "    if n > 0 then\n"
      "      begin\n"
      "      writeln(n);\n"
      "      end\n"
      "    else\n"
      "      writeln('none');\n"
      "    end;\n"
      "\n"
      "  begin\n"
      "  for i := 1 to 3 do\n"
      "    show(i);\n"
      "  end.\n" },
    { "lazarus", 1,
      "unit Demo;\n"
      "\n"
      "interface\n"
      "\n"
      "procedure Show(N: Integer);\n"
      "\n"
      "implementation\n"
      "\n"
      "procedure Show(N: Integer);\n"
      "  begin\n"
      "  case N of\n"
      "    0: WriteLn('zero');\n"
      "    else\n"
      "      WriteLn(N);\n"
      "  end;\n"
      "  end;\n"
      "\n"
      "end.\n" },
    { "modula2", 1,
      "MODULE Demo;\n"
      "\n"
      "VAR\n"
      "  i: INTEGER;\n"
      "\n"
      "PROCEDURE Show(n: INTEGER);\n"
      "BEGIN\n"
      "  IF n > 0 THEN\n"
      "    WriteInt(n)\n"
      "  ELSE\n"
      "    WriteString(\"none\")\n"
      "  END\n"
      "END Show;\n"
      "\n"
      "BEGIN\n"
      "  FOR i := 1 TO 3 DO\n"
      "    Show(i)\n"
      "  END\n"
      "END Demo.\n" },
    { "oberon", 1,
      "MODULE Demo;\n"
      "\n"
      "VAR\n"
      "  i: INTEGER;\n"
      "\n"
      "PROCEDURE Show(n: INTEGER);\n"
      "BEGIN\n"
      "  IF n > 0 THEN\n"
      "    Out.Int(n, 0)\n"
      "  ELSIF n < 0 THEN\n"
      "    Out.String(\"negative\")\n"
      "  ELSE\n"
      "    Out.String(\"none\")\n"
      "  END\n"
      "END Show;\n"
      "\n"
      "BEGIN\n"
      "  WHILE i < 3 DO\n"
      "    Show(i);\n"
      "    INC(i)\n"
      "  END\n"
      "END Demo.\n" },
    { "eiffel", 1,
      "note\n"
      "\tdescription: \"Demo\"\n"
      "deferred class\n"
      "\tDEMO\n"
      "inherit\n"
      "\tANY\n"
      "create\n"
      "\tmake\n"
      "feature -- Access\n"
      "\tcount: INTEGER\n"
      "\tname: STRING\n"
      "invariant\n"
      "\tcounted: count >= 0\n"
      "end\n" },
    { "eiffel", 1,
      "do\n"
      "\tfrom\n"
      "\t\ti := 1\n"
      "\tuntil\n"
      "\t\ti > n\n"
      "\tloop\n"
      "\t\tif i = 2 then\n"
      "\t\t\t-- Two.\n"
      "\t\t\tx := 1\n"
      "\t\telseif i = 3 then\n"
      "\t\t\tx := 2\n"
      "\t\telse\n"
      "\t\t\tinspect i\n"
      "\t\t\twhen 1 then\n"
      "\t\t\t\tcheck x > 0 end\n"
      "\t\t\telse\n"
      "\t\t\t\tacross list as c loop\n"
      "\t\t\t\t\tprint (c.item)\n"
      "\t\t\t\tend\n"
      "\t\t\tend\n"
      "\t\tend\n"
      "\t\ti := i + 1\n"
      "\tend\n"
      "ensure\n"
      "\tdone: i > n\n"
      "rescue\n"
      "\tretry\n"
      "end\n" },
    { "zig", 1,
      "const std = @import(\"std\");\n"
      "\n"
      "pub fn total(xs: []const u32) u32 {\n"
      "    var sum: u32 = 0;\n"
      "    for (xs) |x| {\n"
      "        if (x > 0) {\n"
      "            sum += x;\n"
      "        } else {\n"
      "            sum -= 1;\n"
      "        }\n"
      "    }\n"
      "    switch (sum) {\n"
      "        0 => {},\n"
      "        else => {},\n"
      "    }\n"
      "    if (sum == 1)\n"
      "        return 1;\n"
      "    return sum;\n"
      "}\n" },
    { "d", 1,
      "import std.stdio;\n"
      "\n"
      "int total(int[] xs) @safe {\n"
      "    int sum;\n"
      "    foreach (x; xs) {\n"
      "        if (x > 0) {\n"
      "            sum += x;\n"
      "        } else if (x < -5) {\n"
      "            sum -= 1;\n"
      "        } else {\n"
      "            continue;\n"
      "        }\n"
      "    }\n"
      "    switch (sum) {\n"
      "        case 0:\n"
      "            break;\n"
      "        default:\n"
      "            sum = 1;\n"
      "    }\n"
      "    if (sum == 1)\n"
      "        return 1;\n"
      "    return sum;\n"
      "}\n"
      "\n"
      "struct S {\n"
      "    int a;\n"
      "    this(int a) { this.a = a; }\n"
      "}\n"
      "\n"
      "unittest {\n"
      "    assert(total([1, 2]) == 3);\n"
      "}\n" },
    { "systemc", 1,
      "#include <systemc>\n"
      "\n"
      "SC_MODULE(Counter) {\n"
      "    sc_in<bool> clk;\n"
      "    sc_out<sc_uint<8> > count;\n"
      "\n"
      "    void tick() {\n"
      "        if (clk.read()) {\n"
      "            count.write(count.read() + 1);\n"
      "        } else {\n"
      "            wait();\n"
      "        }\n"
      "    }\n"
      "\n"
      "    SC_CTOR(Counter) {\n"
      "        SC_METHOD(tick);\n"
      "        sensitive << clk;\n"
      "    }\n"
      "};\n"
      "\n"
      "int sc_main(int argc, char **argv) {\n"
      "    switch (argc) {\n"
      "        case 0:\n"
      "            break;\n"
      "        default:\n"
      "            sc_start();\n"
      "    }\n"
      "    return 0;\n"
      "}\n" },
    { "algol68", 1,
      "PROC total = ([] INT xs) INT:\n"
      "BEGIN\n"
      "    INT sum := 0;\n"
      "    FOR k FROM LWB xs TO UPB xs DO\n"
      "        IF xs[k] > 0 THEN\n"
      "            sum +:= xs[k]\n"
      "        ELIF xs[k] < -5 THEN\n"
      "            sum -:= 1\n"
      "        ELSE\n"
      "            SKIP\n"
      "        FI\n"
      "    OD;\n"
      "    CASE sum\n"
      "    IN 0\n"
      "    OUT sum := 1\n"
      "    ESAC;\n"
      "    sum\n"
      "END;\n"
      "\n"
      "print ((total ((1, 2)), newline))\n" },
    { "csharp", 1,
      "using System;\n"
      "\n"
      "namespace Demo\n"
      "{\n"
      "    public class Counter\n"
      "    {\n"
      "        private int count;\n"
      "\n"
      "        public int Next()\n"
      "        {\n"
      "            if (count > 100)\n"
      "            {\n"
      "                throw new Exception(\"full\");\n"
      "            }\n"
      "            else\n"
      "            {\n"
      "                count++;\n"
      "            }\n"
      "            switch (count)\n"
      "            {\n"
      "                case 1:\n"
      "                    return 1;\n"
      "                case 2:\n"
      "                    break;\n"
      "                default:\n"
      "                    break;\n"
      "            }\n"
      "            foreach (var x in list)\n"
      "                Use(x);\n"
      "            return count;\n"
      "        }\n"
      "    }\n"
      "}\n" },
    { "swift", 1,
      "import Foundation\n"
      "\n"
      "enum Kind {\n"
      "    case north\n"
      "    case south\n"
      "}\n"
      "\n"
      "struct Counter {\n"
      "    var count = 0\n"
      "\n"
      "    mutating func next(_ k: Kind) -> Int {\n"
      "        if count > 100 {\n"
      "            count = 0\n"
      "        } else {\n"
      "            count += 1\n"
      "        }\n"
      "        guard count > 0 else {\n"
      "            return 0\n"
      "        }\n"
      "        switch k {\n"
      "        case .north:\n"
      "            return 1\n"
      "        case .south:\n"
      "            break\n"
      "        default:\n"
      "            break\n"
      "        }\n"
      "        return count\n"
      "    }\n"
      "}\n" },
    { "dart", 1,
      "class Counter {\n"
      "  int _count = 0;\n"
      "\n"
      "  @override\n"
      "  int next() {\n"
      "    if (_count > 100) {\n"
      "      throw StateError('full');\n"
      "    } else {\n"
      "      _count++;\n"
      "    }\n"
      "    switch (_count) {\n"
      "      case 1:\n"
      "        return 1;\n"
      "      default:\n"
      "        break;\n"
      "    }\n"
      "    for (var i = 0; i < 3; i++)\n"
      "      print(i);\n"
      "    return _count;\n"
      "  }\n"
      "}\n" },
    { "ada", 1,
      "procedure Demo is\n"
      "   N : Integer := 0;\n"
      "begin\n"
      "   for I in 1 .. 3 loop\n"
      "      if I > 1 then\n"
      "         N := N + I;\n"
      "      else\n"
      "         N := 0;\n"
      "      end if;\n"
      "   end loop;\n"
      "end Demo;\n" },
    { "basic", 1,
      "FOR i = 1 TO 3\n"
      "    IF i > 1 THEN\n"
      "        PRINT i\n"
      "    ELSE\n"
      "        PRINT 0\n"
      "    END IF\n"
      "NEXT i\n" },
    { "perl", 0,
      "#!/usr/bin/env perl\n"
      "# A log summary tool: it's a \"realistic\" program.\n"
      "use strict;\n"
      "use warnings;\n"
      "\n"
      "use Getopt::Long qw(GetOptions);\n"
      "use List::Util qw(\n"
      "    first\n"
      "    sum0\n"
      "    max\n"
      ");\n"
      "\n"
      "our $VERSION = '1.2';\n"
      "my $verbose = 0;\n"
      "my %count;\n"
      "my @patterns = (\n"
      "    qr{ ^ (\\d{4}-\\d\\d-\\d\\d) \\s+ (ERROR|WARN) \\b }x,\n"
      "    qr/^\\s*#/,\n"
      ");\n"
      "\n"
      "GetOptions(\n"
      "    'verbose!' => \\$verbose,\n"
      "    'help'     => sub { usage(0) },\n"
      ") or usage(1);\n"
      "\n"
      "sub usage {\n"
      "    my ($status) = @_;\n"
      "    print STDERR <<~\"END\";\n"
      "        Usage: $0 [--verbose] file...\n"
      "          Don't give \"-\" twice.\n"
      "        END\n"
      "    exit $status;\n"
      "}\n"
      "\n"
      "sub trim {\n"
      "    my $s = shift;\n"
      "    $s =~ s{\n"
      "        ^ \\s+     # leading ' blanks\n"
      "      | \\s+ $\n"
      "    }{}gx;\n"
      "    return $s;\n"
      "}\n"
      "\n"
      "LINE: while (my $line = <>) {\n"
      "    chomp $line;\n"
      "    next LINE if $line =~ /^\\s*$/;\n"
      "    next\n"
      "        unless $line =~ m{$patterns[0]};\n"
      "    my ($date, $level) = ($1, $2);\n"
      "    $count{$date}{$level}++;\n"
      "    print \"seen $level on $date: @{[ length $line ]}\\n\"\n"
      "        if $verbose;\n"
      "}\n"
      "\n"
      "my %h = (y => 1, q => 2, s => 3, if => 4);\n"
      "print $h{q} + $h{y} + $h{ s } + $h{if}, \"\\n\";\n"
      "\n"
      "for my $date (sort keys %count) {\n"
      "    my $e = $count{$date}{ERROR} // 0;\n"
      "    my $w = $count{$date}{WARN} || 0;\n"
      "    if ($e > 10) {\n"
      "        warn \"too many errors on ${date}\\n\";\n"
      "    } elsif ($w / 2 > $e) {\n"
      "        printf \"%s mostly warnings\\n\", $date;\n"
      "    } else {\n"
      "        write;\n"
      "    }\n"
      "}\n"
      "\n"
      "my @sorted =\n"
      "    sort { $a <=> $b }\n"
      "    grep { defined $_ }\n"
      "    map { $count{$_}{ERROR} }\n"
      "    keys %count;\n"
      "\n"
      "my $total = sum0 @sorted;\n"
      "print \"total: $total\\n\" if $total;\n"
      "print \"none\\n\"\n"
      "    unless $total;\n"
      "\n"
      "my $text = \"it's\";\n"
      "$text =~ tr/a-z/A-Z/;\n"
      "$text =~ s (it) (IT);\n"
      "my @w = split /[,;'\"]\\s*/, $text;\n"
      "my $found = first { m?x'y? } @w;\n"
      "print <<ONE, <<'TWO', \"done\\n\";\n"
      "first $text and $h{q}\n"
      "ONE\n"
      "second $notavar ' \"\n"
      "TWO\n"
      "my $x = <<\"END OF TEXT\";\n"
      "value: $total\n"
      "END OF TEXT\n"
      "\n"
      "format STDOUT_TOP =\n"
      "Date        Errors\n"
      "----------  ------\n"
      ".\n"
      "\n"
      "format STDOUT =\n"
      "@<<<<<<<<<  @>>>>>\n"
      "$date,      $e\n"
      ".\n"
      "\n"
      "__END__\n"
      "\n"
      "=head1 NAME\n"
      "\n"
      "It's the end.\n"
      "\n"
      "=cut\n" },
    { "batch", 0,
      "@echo off\n"
      "rem A realistic batch file; it's long.\n"
      "setlocal enabledelayedexpansion\n"
      "set \"SRC=%~dp0src\"\n"
      "set COUNT=0\n"
      "\n"
      "if \"%~1\"==\"\" goto usage\n"
      "if /i not \"%1\"==\"-q\" rem it's quiet\n"
      "if exist \"%SRC%\" (\n"
      "    echo Found %SRC% for %USERNAME%, don't stop\n"
      ") else (\n"
      "    echo No source (yet) in !SRC!\n"
      "    exit /b 1\n"
      ")\n"
      "\n"
      "for %%f in (\"%SRC%\\*.c\") do (\n"
      "    set /a COUNT+=1\n"
      "    if !COUNT! gtr 10 (\n"
      "        echo Too many files\n"
      "    ) else if exist \"%%~nf.obj\" (\n"
      "        del \"%%~nf.obj\"\n"
      "    )\n"
      ")\n"
      "\n"
      "for /f \"tokens=1,2 delims=:\" %%a in ('type list.txt') do rem i"
      "t's %%a\n"
      "if errorlevel 1 rem failed\n"
      "call :build %COUNT% || goto :error\n"
      "xcopy /y /q ^\n"
      "    \"%SRC%\\*.h\" ^\n"
      "    \"%~dp0include\\\"\n"
      "goto :eof\n"
      "\n"
      ":build\n"
      "echo Building %1 files for %ProgramFiles(x86)%\n"
      "exit /b 0\n"
      "\n"
      ":usage\n"
      "echo Usage: %~nx0 [-q] directory\n"
      "echo 50% done, 50% left\n"
      "exit /b 2\n"
      "\n"
      ":error\n"
      "echo Failed with %ERRORLEVEL%.\n"
      "exit /b 1\n" },
    { "batch", 0,
      "@echo off\n"
      ":: A 4NT script.\n"
      "setdos /v0\n"
      "set total=0\n"
      "\n"
      "text\n"
      "    if you read this, don't \"panic\"; rem is not a command here\n"
      "    %USER% stays as it is\n"
      "endtext\n"
      "\n"
      "iff \"%1\" == \"\" then\n"
      "    echo Usage: %0 name\n"
      "    quit 1\n"
      "elseiff isdir %1 then\n"
      "    echo %1 is a directory %+ rem it's one\n"
      "else\n"
      "    gosub count %1\n"
      "endiff\n"
      "\n"
      "do f in *.txt\n"
      "    if %@size[%f] gt 100 rem it's big\n"
      "    set total=%@eval[%total + 1]\n"
      "enddo\n"
      "\n"
      "switch %total\n"
      "    case 0\n"
      "        echo Nothing ^ rem it's empty\n"
      "    default\n"
      "        echo %total files\n"
      "endswitch\n"
      "goto end\n"
      "\n"
      ":count\n"
      "echo Counting %_cwd\n"
      "return\n"
      "\n"
      ":end\n" }
};


static void
start(struct editor *editor, const char *language, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char command[96];

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    snprintf(command, sizeof command, "set_language %s", language);
    CHECK(editor_command(editor, command) == 0);
}


static char *
contents(const struct editor *editor)
{
    size_t length = 0;
    char *text = buffer_to_bytes(editor->buffer, &length);
    char *copy = realloc(text, length + 1);

    if (copy == NULL) {
        return text;
    }
    copy[length] = '\0';

    return copy;
}


static int
text_is(const struct editor *editor, const char *expected, const char *where)
{
    char *got = contents(editor);
    int same = got != NULL && strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s\n  got:\n%s  expected:\n%s", where,
               got != NULL ? got : "(null)\n", expected);
        failures++;
    }
    free(got);

    return same;
}


static size_t
count_lines(const char *text)
{
    size_t n = 0;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            n++;
        }
    }

    return n;
}


/* The text with the white space at the start of the lines taken away. */
static char *
stripped(const char *text)
{
    char *out = malloc(strlen(text) + 1);
    size_t used = 0;
    int at_start = 1;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            at_start = 1;
        } else if (at_start != 0 && (text[i] == ' ' || text[i] == '\t')) {
            continue;
        } else {
            at_start = 0;
        }
        out[used] = text[i];
        used++;
    }
    out[used] = '\0';

    return out;
}


static void
indent_all(struct editor *editor, size_t lines)
{
    size_t l;
    char command[48];

    for (l = 1; l <= lines; l++) {
        snprintf(command, sizeof command, "indent_line %lu",
                 l);
        CHECK(editor_command(editor, command) == 0);
    }
}


/* The width of the white space at the start of a line (tabs count 4). */
static size_t
width_of(const char *line, size_t length)
{
    size_t width = 0;
    size_t i;

    for (i = 0; i < length && (line[i] == ' ' || line[i] == '\t'); i++) {
        width += line[i] == '\t' ? 4 : 1;
    }

    return width;
}


static int
starts_with_word(const char *line, size_t length, const char *words)
{
    size_t i = 0;
    const char *at = words;

    while (i < length && (line[i] == ' ' || line[i] == '\t')) {
        i++;
    }
    while (*at != '\0') {
        size_t n = strcspn(at, " ");

        if (n > 0 && i + n <= length && strncmp(line + i, at, n) == 0 &&
            (i + n == length || line[i + n] == ' ' || line[i + n] == ':' ||
             line[i + n] == '\n')) {
            return 1;
        }
        at += n;
        while (*at == ' ') {
            at++;
        }
    }

    return 0;
}


/* Whether the rules of a language whose blocks are made by the indent
 * (Python) can find the indent of the line (from zero) in the sample: it is
 * the indent of the line above, one step in after a colon, one step out after
 * return, break, continue, pass or raise, or the line starts with a word
 * which continues a block (else, elif, except, finally). */
static int
derivable(const char *text, size_t wanted)
{
    const char *line = text;
    const char *previous = NULL;
    size_t previous_length = 0;
    size_t number = 0;

    while (*line != '\0') {
        size_t length = strcspn(line, "\n");

        if (number == wanted) {
            size_t width = width_of(line, length);
            size_t before;

            if (previous == NULL) {
                return width == 0;
            }
            before = width_of(previous, previous_length);
            if (starts_with_word(line, length, "else elif except finally")) {
                return 1;
            }
            if (previous_length > 0 && previous[previous_length - 1] == ':') {
                return width == before + 4;
            }
            if (starts_with_word(previous, previous_length,
                                 "return break continue pass raise")) {
                return before >= 4 && width == before - 4;
            }

            return width == before;
        }
        if (length > 0) {
            previous = line;
            previous_length = length;
        }
        number++;
        line += length;
        if (*line == '\n') {
            line++;
        }
    }

    return 0;
}


static void
indent_derivable(struct editor *editor, const char *text, size_t lines)
{
    size_t l;
    char command[48];

    for (l = 1; l <= lines; l++) {
        if (derivable(text, l - 1) != 0) {
            snprintf(command, sizeof command, "indent_line %lu",
                     l);
            CHECK(editor_command(editor, command) == 0);
        }
    }
}


static void
test_samples(void)
{
    size_t i;

    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        struct editor editor;
        size_t n = count_lines(samples[i].text);
        char where[96];

        start(&editor, samples[i].language, samples[i].text);

        /* Property 1: a well indented file does not change, and indenting
         * again does not change it either. */
        snprintf(where, sizeof where, "%s: indent of a good file",
                 samples[i].language);
        if (samples[i].restorable != 0) {
            indent_all(&editor, n);
            text_is(&editor, samples[i].text, where);
            indent_all(&editor, n);
        } else {
            indent_derivable(&editor, samples[i].text, n);
            text_is(&editor, samples[i].text, where);
            indent_derivable(&editor, samples[i].text, n);
        }
        text_is(&editor, samples[i].text, where);
        editor_free(&editor);
        if (samples[i].restorable != 0) {
            char *plain = stripped(samples[i].text);

            /* Property 2: the indent comes back from the text alone. */
            start(&editor, samples[i].language, plain);
            indent_all(&editor, n);
            snprintf(where, sizeof where, "%s: indent from nothing",
                     samples[i].language);
            text_is(&editor, samples[i].text, where);
            editor_free(&editor);
            free(plain);
        }
    }
}


static void
test_width(void)
{
    struct editor editor;
    char *got;

    start(&editor, "c", "if (a) {\nb();\n}\n");
    CHECK(editor_command(&editor, "language_param c indent-width \"2\"") ==
          0);
    indent_all(&editor, 3);
    text_is(&editor, "if (a) {\n  b();\n}\n", "indent-width 2 in C");
    CHECK(editor_command(&editor, "language_param c indent-width \"5\"") ==
          0);
    indent_all(&editor, 3);
    text_is(&editor, "if (a) {\n     b();\n}\n", "indent-width 5 in C");
    CHECK(editor_command(&editor, "language_param c indent-width \"tabs\"") ==
          0);
    indent_all(&editor, 3);
    text_is(&editor, "if (a) {\n   b();\n}\n", "indent-width back to tabs");

    /* The tab interval is not the indent step: with tabs and a width of 2
     * the indent of two levels is 4 columns. */
    CHECK(editor_command(&editor, "language_param c indent-width \"2\"") ==
          0);
    CHECK(editor_command(&editor, "language_param c tabs \"8\"") == 0);
    CHECK(editor_command(&editor, "language_param c use-tabs \"true\"") == 0);
    CHECK(buffer_load_bytes(editor.buffer, "a {\nb {\nc;\n}\n}\n", 15) == 0);
    indent_all(&editor, 5);
    got = contents(&editor);
    CHECK_TEXT(got, "a {\n  b {\n    c;\n    }\n}\n");
    free(got);
    editor_free(&editor);
}


static void
test_keys(void)
{
    struct editor editor;

    /* The cursor line is indented without a mark, and nothing else. */
    start(&editor, "c", "int f(void)\n{\n  a;\n      b;\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "indent::reindent_key") == 0);
    text_is(&editor, "int f(void)\n{\n   a;\n      b;\n}\n", "reindent line");
    editor_free(&editor);

    /* The marked lines are indented. */
    start(&editor, "c", "int f(void)\n{\n  a;\n      b;\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "mark 2") == 0);
    CHECK(editor_command(&editor, "move_abs 4 1") == 0);
    CHECK(editor_command(&editor, "indent::reindent_key") == 0);
    text_is(&editor, "int f(void)\n{\n   a;\n   b;\n}\n", "reindent block");
    editor_free(&editor);

    /* A paste of lines is indented, and the lines around it are not. */
    start(&editor, "c", "int f(void)\n{\nint a;\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "set_scrap_info \"if (a) {\\nb();\\n}\\n\" "
                         "3") == 0);
    CHECK(editor_command(&editor, "indent::paste_key") == 0);
    text_is(&editor,
            "int f(void)\n{\n   if (a) {\n      b();\n      }\nint a;\n}\n",
            "paste lines");
    editor_free(&editor);

    /* A paste of characters leaves the line it starts in alone. */
    start(&editor, "c", "int f(void)\n{\n   a = ;\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 8") == 0);
    CHECK(editor_command(&editor, "set_scrap_info \"1 +\\n        b\" 1") ==
          0);
    CHECK(editor_command(&editor, "indent::paste_key") == 0);
    text_is(&editor, "int f(void)\n{\n   a = 1 +\n      b;\n}\n",
            "paste characters");
    editor_free(&editor);

    /* A paste which starts in the indent indents its first line too. */
    start(&editor, "c", "int f(void)\n{\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "set_scrap_info \"x;\\n  y;\\n\" 1") == 0);
    CHECK(editor_command(&editor, "indent::paste_key") == 0);
    text_is(&editor, "int f(void)\n{\n   x;\n   y;\n}\n", "paste in indent");
    editor_free(&editor);

    /* A scrap of columns is pasted as it is. */
    start(&editor, "c", "int f(void)\n{\n   a;\n   b;\n}\n");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "set_scrap_info \"  \\n  \" 2") == 0);
    CHECK(editor_command(&editor, "indent::paste_key") == 0);
    text_is(&editor, "int f(void)\n{\n     a;\n     b;\n}\n",
            "paste columns");
    editor_free(&editor);

    /* A line of blanks or tabs becomes empty, and the text stays. */
    start(&editor, "c", "int f(void)\n{\n\t\t\n   \n   x;\n}\n");
    CHECK(editor_command(&editor, "indent_line 3") == 0);
    CHECK(editor_command(&editor, "indent_line 4") == 0);
    CHECK(editor_command(&editor, "indent_line 5") == 0);
    text_is(&editor, "int f(void)\n{\n\n\n   x;\n}\n", "blank lines");
    editor_free(&editor);

    /* An empty scrap does nothing. */
    start(&editor, "c", "int x;\n");
    CHECK(editor_command(&editor, "indent::paste_key") == 0);
    text_is(&editor, "int x;\n", "paste of nothing");
    editor_free(&editor);
}


/* The result of a command which returns a number. */
static int64_t
number_of(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value;

    memset(&result, 0, sizeof result);
    CHECK(macro_execute(editor->engine, command, &result, &error) == 0);
    value = result.type == MACRO_INT ? result.i : -1;
    macro_value_clear(&result);

    return value;
}


/* The closing parenthesis of a case pattern is not a wrong bracket, and a
 * real one still is; Python lines up else and elif with their if. */
static void
test_rules(void)
{
    struct editor editor;
    char *got;

    start(&editor, "shell", "case $x in\n    a|b)\n        echo ab\n"
          "        ;;\n    *)\n        echo ($y\n        ;;\nesac\n");
    CHECK(number_of(&editor, "brace::check") == 0);
    editor_free(&editor);
    start(&editor, "shell", "case $x in\n    a|b)\n        echo ab\n"
          "        ;;\nesac\nf=(1 2)\n");
    CHECK(number_of(&editor, "brace::check") == 1);
    editor_free(&editor);

    start(&editor, "python", "if a:\n    if b:\n        c = 1\n        "
          "continue\n else:\n        d = 2\n        pass\n      else:\n"
          "    e = 3\n");
    CHECK(editor_command(&editor, "indent_line 5") == 0);
    CHECK(editor_command(&editor, "indent_line 8") == 0);
    got = contents(&editor);
    CHECK_TEXT(got, "if a:\n    if b:\n        c = 1\n        continue\n"
               "    else:\n        d = 2\n        pass\nelse:\n"
               "    e = 3\n");
    free(got);
    editor_free(&editor);
}


/* Read a file of tests/samples into memory from malloc. */
static char *
sample_file(const char *name)
{
    char path[PATH_MAX];
    char *text = NULL;
    size_t length = 0;
    FILE *file;

    snprintf(path, sizeof path, "%s/../tests/samples/%s",
             LMSB_MACROS_SOURCE, name);
    file = fopen(path, "rb");
    CHECK(file != NULL);
    if (file != NULL) {
        text = calloc(1, 65536);
        if (text != NULL) {
            length = fread(text, 1, 65535, file);
        }
        CHECK(length > 0 && length < 65535);
        fclose(file);
    }

    return text;
}


/* Whether a line of "length" bytes opens or closes a string of three
 * quotes: it ends in them, or it starts with them. */
static int
turns_string(const char *text, size_t length, int inside)
{
    size_t first = strspn(text, " ");

    if (inside != 0) {
        return strncmp(text + first, "\"\"\"", 3) == 0;
    }

    return length >= 3 && strncmp(text + length - 3, "\"\"\"", 3) == 0;
}


/* The text with the indent taken away, except from the lines which a
 * backslash adds to the line above and those inside a string of three
 * quotes (the indent leaves them alone). */
static char *
flattened(const char *text)
{
    char *result = calloc(1, strlen(text) + 1);
    size_t used = 0;
    int joined = 0;
    int inside = 0;

    while (result != NULL && *text != '\0') {
        size_t length = strcspn(text, "\n");
        size_t skip = joined != 0 || inside != 0 ? 0 : strspn(text, " ");

        joined = length > 0 && text[length - 1] == '\\';
        if (turns_string(text, length, inside) != 0) {
            inside = inside == 0;
        }
        if (text[length] == '\n') {
            length++;
        }
        memcpy(result + used, text + skip, length - skip);
        used += length - skip;
        text += length;
    }

    return result;
}


/* Realistic source files: indenting them changes nothing, and the indent
 * comes back from the text alone. */
static void
test_files(void)
{
    static const char *const files[][2] = {
        { "verilog", "fifo.sv" },
        { "vhdl", "top.vhd" },
        { "csharp", "shop.cs" },
        { "swift", "app.swift" },
        { "dart", "app.dart" },
        { "zig", "main.zig" },
        { "d", "app.d" },
        { "prolog", "queens.pro" },
        { "lisp", "app.lisp" },
        { "pl1", "payroll.pl1" },
        { "systemc", "adder.cpp" },
        { "algol68", "sample.a68" },
        { "forth", "app.fs" },
        { "r", "report.R" }
    };
    size_t i;

    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        struct editor editor;
        char *text = sample_file(files[i][1]);
        char *plain;
        size_t n;

        if (text == NULL) {
            continue;
        }
        n = count_lines(text);
        start(&editor, files[i][0], text);
        indent_all(&editor, n);
        text_is(&editor, text, files[i][1]);
        editor_free(&editor);
        plain = flattened(text);
        CHECK(plain != NULL);
        if (plain != NULL) {
            start(&editor, files[i][0], plain);
            indent_all(&editor, n);
            text_is(&editor, text, files[i][1]);
            editor_free(&editor);
        }
        free(plain);
        free(text);
    }
}


/* One well indented text for each case of the items C101 to C105: the
 * indent comes back from the text without its indent. */
static const char *const cases[][2] = {
    /* C#: "#region" with the code, "#if" in column one, attributes. */
    { "csharp",
      "class A\n{\n    #region R\n    [Fact]\n    void F()\n    {\n"
      "#if X\n        g();\n#endif\n    }\n    #endregion\n}\n" },
    /* C#: lines which go on. */
    { "csharp",
      "class A\n{\n    A(int x)\n        : base(x)\n    {\n"
      "        var q = xs\n            .Where(x => x)\n"
      "            .Select(x => new\n            {\n"
      "                x,\n            })\n            .ToList();\n"
      "        var t =\n            a +\n            b;\n"
      "        var l = ok\n            ? 1\n            : 2;\n"
      "    }\n}\n" },
    /* Swift: labels level with the switch, and a list of them. */
    { "swift",
      "func f() {\n    switch x {\n    case .a,\n        .b:\n"
      "        g()\n    @unknown default:\n        break\n    }\n}\n"
      "enum E {\n    case a\n    case b\n}\n" },
    /* Swift: lines which go on. */
    { "swift",
      "func f() {\n    let n = items\n        .map { x in\n"
      "            x\n        }\n        .sorted()\n"
      "    VStack {\n        Text(\"a\")\n            .bold()\n    }\n"
      "    .padding()\n    let t =\n        a &&\n        b\n}\n" },
    /* Dart: cascades, chains, initializers, collection control lines. */
    { "dart",
      "class A {\n  A()\n      : a = 1,\n        b = 2;\n\n"
      "  void f() {\n    final s = StringBuffer()\n      ..write(1)\n"
      "      ..write(2);\n    final r = x\n        .map((e) {\n"
      "          return e;\n        })\n        .toList();\n"
      "    final l = [\n      for (final e in r)\n        e,\n    ];\n"
      "  }\n}\n" },
    /* Zig: after "=", "orelse" and "catch", and multiline strings. */
    { "zig",
      "fn f() void {\n    const a =\n        g() orelse\n        h();\n"
      "    const b = g() catch\n        0;\n    const c = g()\n"
      "        orelse 1;\n    const s =\n        \\\\one {\n"
      "        \\\\two\n    ;\n    p(\n        \\\\x\n"
      "    , .{});\n}\n" },
    /* Zig: the values of an "if" which is a value. */
    { "zig",
      "fn f() void {\n    const x = if (a)\n        b\n    else\n"
      "        c;\n    g(x);\n}\n" },
    /* R: after an operator, and control lines without braces. */
    { "r",
      "f <- function(x) {\n  y <- x %>%\n    g() |>\n    h()\n"
      "  z <-\n    y +\n    1\n  if (x)\n    y\n  else\n    z\n"
      "  for (i in x)\n    print(i)\n  while (a &&\n         b)\n"
      "    next\n  if (x) stop()\n  y\n}\ng <- function(a)\n  a\nh()\n" }
};


static void
test_cases(void)
{
    size_t i;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct editor editor;
        char *plain = flattened(cases[i][1]);
        size_t n = count_lines(cases[i][1]);
        char where[64];

        CHECK(plain != NULL);
        if (plain == NULL) {
            continue;
        }
        snprintf(where, sizeof where, "%s: case %zu", cases[i][0], i);
        start(&editor, cases[i][0], plain);
        indent_all(&editor, n);
        text_is(&editor, cases[i][1], where);
        editor_free(&editor);
        free(plain);
    }
}


int
main(void)
{
    test_rules();
    test_cases();
    test_files();
    test_samples();
    test_width();
    test_keys();
    if (failures != 0) {
        printf("test_reindent: %d failures\n", failures);

        return 1;
    }
    printf("test_reindent: all checks passed\n");

    return 0;
}
