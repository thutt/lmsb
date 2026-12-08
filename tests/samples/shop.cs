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

using System;
using System.Collections.Generic;
using System.Linq;

namespace Shop.Orders;

#nullable enable

[Serializable]
public sealed class Order<T>
    where T : class, new()
{
    private static readonly string[] Names = { "a", "b" };
    private readonly Dictionary<string, int> _stock = new()
    {
        ["apple"] = 3,
        ["pear"] = 0,
    };

    #region Properties
    public int Count => _stock.Count;

    [Obsolete("use Count")]
    public int Total
    {
        get { return _stock.Values.Sum(); }
        private set => _total = value;
    }
    #endregion

    public Order(string name)
        : base(name)
    {
        Name = name ?? throw new ArgumentNullException(nameof(name));
    }

    #region Methods
    public string Describe(IReadOnlyList<int> ids)
    {
        var first = $"{_stock["apple"]} apples, {ids.Count,5:N0} ids";
        var path = $@"C:\{Name.Replace("\\", "/")}\{{literal}}";
        var raw = """""
            A raw string with """" inside and { braces.
            """"";
        var json = $$"""
            { "name": "{{Name}}", "when": "{{DateTime.Now:yyyy "x"}}" }
            """;
        var query = ids
            .Where(x => x > 0)
            .Select(x => new
            {
                Id = x,
                Label = $"#{x:D4} {(x > 1 ? "many" : "one")}",
            })
            .ToList();
        var sorted = from id in ids
            where id > 2
            orderby id
            select id;
        bool ok = query.Count > 0
            && ids.Count > 0
            || Name.Length == 0;
        var label = ok
            ? "yes"
            : "no";
        var total =
            query.Count +
            ids.Count;

        foreach (var item in query)
            Console.WriteLine(item);

        if (ok)
        {
            Console.WriteLine(string.Join(
                ", ", Names));
        }
        else if (!ok)
            return "none";
        else
        {
            total--;
        }

        switch (total)
        {
            case 0:
                break;
            case 1:
            case 2:
                return label;
            default:
                break;
        }

        var kind = total switch
        {
            0 => "empty",
            > 10 => "big",
            _ => "other",
        };

        using (var scope = new Scope())
        {
            scope.Run(() =>
            {
                total++;
            });
        }

        try
        {
            Save(first, path);
        }
        catch (Exception e) when (e.Message != null)
        {
            Log($"failed: {e.Message}");
        }
        finally
        {
            Close();
        }

        return new T().ToString() ?? kind;
    }
    #endregion
}
