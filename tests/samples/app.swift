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

import Foundation
import SwiftUI

enum Kind: String {
    case plain
    case fancy = "fan"
    case other(Int)
}

struct Item: Identifiable {
    let id: Int
    var name: String
    var tags: [String] = [
        "new",
        "sale",
    ]
}

@MainActor
final class Store: ObservableObject {
    @Published private(set) var items: [Item] = []
    private let pattern = /^[a-z]+\/[0-9]*$/

    var title: String {
        "\(items.count) items in \(items.first?.name ?? "no \"store\"")"
    }

    func describe(_ kind: Kind) -> String {
        let width = 10 / 2
        let rx = #/ [0-9]+ "x" /#
        let raw = #"a "quote" \#(items.map { $0.name }.joined(", "))"#
        let long = """
            Total: \(items.filter { $0.id > 0 }.count)
            Name: \(name(for: "x"))
            """
        switch kind {
        case .plain:
            return "plain \(width)"
        case .fancy where width > 1:
            return rx
        case .other(let n):
            if n > 0 {
                return raw
            }
            return long
        default:
            break
        }

        let names = items
            .filter { $0.id > 0 }
            .map { item in
                item.name.uppercased()
            }
            .sorted()

        guard let first = names.first,
            first.count > 0 else {
            return ""
        }

        if let match = first.firstMatch(of: /[A-Z]+/),
            match.0.count > 1 {
            print("matched \(match.0)")
        } else {
            print("none")
        }

        let ok = first.count > 1
            && width > 0
        let total =
            names.count +
            width
        let label = ok
            ? "yes"
            : "no"

        for name in names where name != "" {
            print(name, label, total)
        }
        return first
    }

    func add(
        name: String,
        tags: [String] = []
    ) -> Item {
        let item = Item(id: items.count, name: name,
                        tags: tags)
        items.append(item)
        return item
    }
}

struct ContentView: View {
    @StateObject private var store = Store()

    var body: some View {
        VStack {
            Text(store.title)
                .font(.title)
                .padding()
            List(store.items) { item in
                Row(item: item)
            }
        }
        .padding()
        .onAppear {
            _ = store.add(name: "first")
        }
    }
}
