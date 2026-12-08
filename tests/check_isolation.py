# Copyright (c) 2026 Logic Magicians Software
#
# lmsb is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free
# Software Foundation, either version 3 of the License, or (at your option)
# any later version.
#
# lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
# WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
# FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
# details.
#
# You should have received a copy of the GNU General Public License along
# with lmsb.  If not, see <https://www.gnu.org/licenses/>.

# No test may read or change the data of the person who runs it.  A script
# which starts the program must first give it a home directory, a
# configuration file and a state directory of its own, and the Makefile must
# do the same for every test program.  This program checks both.  Usage:
#
#     python3 -I -B check_isolation.py EDITOR-DIRECTORY

import glob
import os
import re
import sys

NEEDED = [
    ('export HOME=', r'^\s*export HOME="\$\{work\}/'),
    ('export LMSB_CONFIG=', r'^\s*export LMSB_CONFIG="\$\{work\}/'),
    ('export LMSB_STATE_DIR=', r'^\s*export LMSB_STATE_DIR="\$\{work\}/'),
    ('unset XDG_CONFIG_HOME', r'^\s*unset .*\bXDG_CONFIG_HOME\b'),
    ('unset XDG_STATE_HOME', r'^\s*unset .*\bXDG_STATE_HOME\b'),
]


def main():
    top = sys.argv[1]
    scripts = sorted(glob.glob(os.path.join(top, 'scripts', 'x*')))
    scripts.append(os.path.join(top, 'keys', 'xkeys'))
    bad = 0

    for path in scripts:
        with open(path, encoding='ascii') as stream:
            text = stream.read()
        for name, pattern in NEEDED:
            if re.search(pattern, text, re.M) is None:
                print('check_isolation: %s lacks: %s' % (path, name))
                bad += 1

    with open(os.path.join(top, 'Makefile'), encoding='ascii') as stream:
        text = stream.read()
    for name in ('HOME=', 'LMSB_CONFIG=', 'LMSB_STATE_DIR='):
        if re.search(r'^TEST_ENV\b.*(\\\n.*)*\b' + name, text, re.M) is None:
            print('check_isolation: TEST_ENV of the Makefile lacks: ' + name)
            bad += 1

    if bad != 0:
        return 1
    print('check_isolation: %d scripts and the tests keep away from the user'
          % len(scripts))
    return 0


if __name__ == '__main__':
    sys.exit(main())
