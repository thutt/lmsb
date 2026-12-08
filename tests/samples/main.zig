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

const std = @import("std");

const Allocator = std.mem.Allocator;
const Visitor = *const fn (u8) void;

pub const Error = error{
    Empty,
    TooLong,
};

const usage =
    \\usage: tool [options] {file
    \\  -h  "help" (
    \\
;

const Shape = union(enum) {
    circle: f32,
    square: f32,

    pub fn area(self: Shape) f32 {
        return switch (self) {
            .circle => |r| std.math.pi * r * r,
            .square => |s| s * s,
        };
    }
};

fn find(list: []const u8, byte: u8) ?usize {
    for (list, 0..) |item, i| {
        if (item == byte)
            return i;
    }
    return null;
}

fn visit(list: []const u8, v: fn (u8) void) void {
    for (list) |b| v(b);
}

pub fn run(allocator: Allocator, args: []const []const u8) !void {
    var out = std.ArrayList(u8).init(allocator);
    defer out.deinit();

    const first = if (args.len > 0) args[0] else return Error.Empty;
    const index =
        find(first, '/') orelse
        first.len;
    const value = parse(first) catch
        0;
    const other = parse(first)
        catch |err| switch (err) {
            error.Overflow => 1,
            else => return err,
        };
    const total = index +
        value +
        other;
    const ok = total > 0 and
        first.len > 0;

    try out.writer().print(
        \\total: {d}
        \\ok: {}
    , .{ total, ok });
    try out.appendSlice(
        \\done
    );

    const message: []const u8 =
        \\a long
        \\message
    ;
    const point: Point = .{
        .x = 1,
        .y = 2,
    };

    var i: usize = 0;
    while (i < total) : (i += 1) {
        switch (i) {
            0 => {},
            1...5 => |n| {
                std.debug.print("{d}\n", .{n});
            },
            else => break,
        }
    }

    if (ok) {
        std.debug.print("{s}{s}\n", .{ message, point });
    } else if (total == 0) {
        return;
    } else {
        unreachable;
    }
}

test "find a byte" {
    try std.testing.expectEqual(@as(?usize, 1), find("ab", 'b'));
}
