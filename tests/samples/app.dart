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

import 'dart:async';
import 'package:flutter/material.dart';

typedef Pair = (int, String);

class Repository<T> {
  Repository(this.name, {this.limit = 10})
      : assert(limit > 0),
        _items = <T>[];

  final String name;
  final int limit;
  final List<T> _items;

  static const labels = {
    'a': 'Alpha',
    'b': 'Beta',
  };

  int get count => _items.length;

  (int, String) summary() {
    return (count, '${labels['a']} has ${count > 1 ? "many" : 'one'}');
  }

  describe(String key) {
    final text = "value: ${labels["a"] ?? '${key}'} \${no}";
    final raw = r'a ${not} hole';
    final long = '''
Name: ${labels['b']}
''';
    return '$text $raw $long';
  }

  Future<void> load() async {
    final result = await fetch(name)
        .then((value) {
          return value;
        })
        .catchError((e) => null);
    final builder = StringBuffer()
      ..write('a')
      ..writeln('b');
    final ok = result != null &&
        builder.isNotEmpty;
    final label = ok
        ? 'yes'
        : 'no';
    final total =
        count +
        limit;

    if (!ok)
      return;
    else
      print(label);

    for (var i = 0; i < total; i++) {
      switch (i) {
        case 0:
          continue;
        case 1:
          break;
        default:
          print('$i');
      }
    }

    try {
      await save(
        builder.toString(),
        retries: 3,
      );
    } on TimeoutException catch (e) {
      print('timeout ${e.message}');
    } finally {
      close();
    }
  }
}

class Home extends StatelessWidget {
  const Home({super.key});

  @override
  Widget build(BuildContext context) {
    final names = ['a', 'b']
        .map((n) => n.toUpperCase())
        .toList();
    return Scaffold(
      appBar: AppBar(title: Text('Home')),
      body: ListView(
        children: [
          for (final n in names)
            Text(n),
          if (names.isEmpty)
            const Text('none'),
          ...names.map(Text.new),
        ],
      ),
    );
  }
}

main() {
  runApp(const MaterialApp(home: Home()));
}
