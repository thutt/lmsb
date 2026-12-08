// Copyright (c) 2026 Logic Magicians Software
//
// lmsb is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free
// Software Foundation, either version 3 of the License, or (at your option)
// any later version.
//
// lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
// WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
// details.
//
// You should have received a copy of the GNU General Public License along
// with lmsb.  If not, see <https://www.gnu.org/licenses/>.

module inventory;

import std.stdio;
import std.algorithm : map, filter, sort;
import std.range;

/// The kinds of items which are stored.
enum Kind : ubyte
{
    tool,
    part,
    other,
}

/**
 * One line of the stock list.
 */
struct Item
{
    string name;
    int count;
    Kind kind = Kind.other;

    /// The value of the line.
    @property int total() const @safe pure nothrow
    {
        return count * 2;
    }

    bool opEquals(const Item rhs) const
    {
        return name == rhs.name && count == rhs.count;
    }
}

/+ A nested comment
/+ inside +/
still a comment +/

class Stock(T) : Base
{
    private T[] items;
    private int[string] index;

    this(size_t size)
    {
        items.length = size;
    }

    ~this()
    {
        items = null;
    }

    void add(T item)
    {
        if (item.count < 0)
        {
            throw new Exception("negative");
        }
        else if (item.count == 0)
        {
            return;
        }
        else
        {
            items ~= item;
        }
        foreach (i, x; items)
        {
            if (x == item)
                index[x.name] = cast(int) i;
        }
        for (int j = 0; j < 3; j++)
            writeln(j);
        while (items.length > 100)
            items = items[1 .. $];
        do
        {
            writeln("x");
        } while (false);
    }

    string describe(Kind k)
    {
        switch (k)
        {
            case Kind.tool:
                return "tool";
            case Kind.part:
                goto default;
            default:
                return "other";
        }
    }

    auto sorted()
    {
        return items.sort!((a, b) => a.name < b.name)
            .map!(a => a.name)
            .array;
    }
}

template Twice(T)
{
    T twice(T x)
    {
        return x + x;
    }
}

T[] filtered(T)(T[] input, bool delegate(T) pred)
{
    T[] result;
    foreach (x; input)
    {
        if (pred(x))
            result ~= x;
    }
    return result;
}

int total(int[] values)
in
{
    assert(values.length > 0);
}
do
{
    int sum;
    scope (exit) writeln(sum);
    foreach (v; values)
    {
        sum += v;
    }
    return sum;
}

void main(string[] args)
{
    auto name = q"EOS
text of a delimited string
EOS";
    auto code = q{int x = 1;};
    auto path = r"C:\dir" ~ `raw`;
    auto stock = new Stock!Item(10);
    stock.add(Item("bolt", 3, Kind.part));
    version (Windows)
    {
        writeln("windows");
    }
    else
    {
        writeln("other");
    }
    int[] list = [
        1, 2,
        3, 4,
    ];
    auto sum = list[0] +
        list[1] +
        list[2];
    writeln(sum,
            code);
    try
    {
        stock.describe(Kind.tool);
    }
    catch (Exception e)
    {
        writeln(e.msg);
    }
    finally
    {
        writeln("done");
    }
}

unittest
{
    Item i = Item("a", 1);
    assert(i.total == 2);
}
