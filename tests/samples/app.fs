\ Copyright (c) 2026 Logic Magicians Software
\
\ lmsb is free software: you can redistribute it and/or modify it under
\ the terms of the GNU General Public License as published by the Free
\ Software Foundation, either version 3 of the License, or (at your option)
\ any later version.
\
\ lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
\ WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
\ FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
\ details.
\
\ You should have received a copy of the GNU General Public License along
\ with lmsb.  If not, see <https://www.gnu.org/licenses/>.

\ A small inventory in Forth.

require strings.fs

decimal

16 constant limit
variable total
create table 10 cells allot
defer report

( A stack comment which goes over
two lines. )

: square ( n -- n*n )
    dup * ;

: clamp ( n lo hi -- n' )
    rot min max ;

: sum-to ( n -- sum )
    0 swap 1+ 0 do
        i +
    loop ;

: sign-name ( n -- )
    dup 0< if
        drop ." negative"
    else
        0= if ." zero" else ." positive" then
    then cr ;

: describe ( n -- )
    case
        1 of ." one" endof
        2 of ." two" endof
        ." other"
    endcase ;

: countdown ( n -- )
    begin
        dup . 1-
        dup 0=
    until drop ;

: echo ( -- )
    begin
        key dup 27 <>
    while
        emit
    repeat drop ;

: fill-table ( -- )
    10 0 do
        i square table i cells + !
        i 5 = if leave then
    loop ;

: shout ( c-addr u -- )
    ?do
        dup i + c@ toupper emit
    loop drop ;

: numbers ( -- )
    $ff . #10 . %1010 . 0x1F . -5 . 1. . 3.14e0 f. 1e f.
    [char] A emit 'a' emit ;

: messages ( -- )
    s" hello, world" type cr
    .( compiling ) cr
    s\" tab\there" type
    abort" failed" ;

: counter ( "name" -- )
    create 0 ,
    does> 1 over +! @ ;

:noname ( -- ) ." anonymous" cr ; is report

[defined] gforth [if]
    : version ( -- ) ." gforth" cr ;
[else]
    : version ( -- ) ." other" cr ;
[then]

\ The words 2dup, 1+ and >r are single words, so are a\b and (x).
: pairs ( a b -- )
    2dup + >r - r> * a\b (x) ;

: main ( -- )
    limit sum-to total !
    total @ sign-name
    3 describe
    report
    bye ;

main
