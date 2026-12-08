% Copyright (c) 2026 Logic Magicians Software
%
% lmsb is free software: you can redistribute it and/or modify it under
% the terms of the GNU General Public License as published by the Free
% Software Foundation, either version 3 of the License, or (at your option)
% any later version.
%
% lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
% WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
% FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
% details.
%
% You should have received a copy of the GNU General Public License along
% with lmsb.  If not, see <https://www.gnu.org/licenses/>.

% A sample of Prolog: the n queens problem, a list library, a small
% grammar and some tests.

:- module(queens, [queens/2, safe/1, add_up/2, greeting//0]).
:- use_module(library(lists)).
:- use_module(library(apply)).
:- dynamic seen/1.
:- discontiguous helper/2.

/* The board is a list of columns: the queen of row R stands in the column
which the R-th element gives. */

queens(N, Queens) :-
    numlist(1, N, Columns),
    permutation(Columns, Queens),
    safe(Queens).

safe([]).
safe([Q|Qs]) :-
    no_attack(Q, Qs, 1),
    safe(Qs).

no_attack(_, [], _).
no_attack(Q, [Q1|Qs], Distance) :-
    Q =\= Q1 + Distance,
    Q =\= Q1 - Distance,
    Next is Distance + 1,
    no_attack(Q, Qs, Next).

add_up([], 0).
add_up([X|Xs], Sum) :-
    add_up(Xs, Rest),
    Sum is X + Rest.

classify(N, Class) :-
    (   N < 0
    ->  Class = negative
    ;   N =:= 0
    ->  Class = zero
    ;   Class = positive
    ).

describe(Term, Text) :-
    (   atom(Term)
    ->  format(atom(Text), "atom ~w", [Term])
    ;   number(Term)
    ->  format(atom(Text), "number ~w", [Term])
    ;   Text = 'something else, don''t ask'
    ).

first_char(Atom, Code) :-
    atom_codes(Atom, [Code|_]),
    (   Code == 0'a
    ;   Code == 0'\n
    ;   Code == 0'''
    ).

count(Goal, Count) :-
    findall(x,
            Goal,
            Xs),
    length(Xs, Count).

remember(X) :-
    \+ seen(X),
    assertz(seen(X)),
    write(X), nl.

helper(a, 1).
helper(b, 2).

greeting --> [hello], name.
greeting --> [hi],
    name,
    { write(done) }.

name --> [world].
name --> [prolog].

radix(X) :-
    X is 16'FF + 0x1F + 0b101 + 1.5e3 + 1_000.

:- begin_tests(queens).

test(four) :-
    queens(4, Qs),
    Qs == [2, 4, 1, 3].

test(none, [fail]) :-
    queens(3, _).

:- end_tests(queens).
