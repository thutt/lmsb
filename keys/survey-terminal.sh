#!/bin/bash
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
#
# Run the key survey inside one terminal, once for each way in which the
# terminal can describe keys.  A virtual X display and the window manager
# openbox are started for the purpose.  Usage:
#
#     survey-terminal.sh DISPLAY-NUMBER OUTPUT-DIRECTORY TERMINAL [SET ...]
#
# Each SET is one of: plain, application, modify, kitty.  The default is all
# of them.  The results are in OUTPUT-DIRECTORY/TERMINAL-SET.txt.  The
# programs ttyprobe (built from ttyprobe.c) and keymatrix.py are used from the
# directory of this script.
#
set -o pipefail;
set -o nounset;
set -o errexit;

here="$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")";
readonly here;
readonly font="DejaVu Sans Mono";


# The modes of ttyprobe for the named set of modes.
function modes_of
{
    case "${1}" in
        plain)       echo "";;
        application) echo "keypad cursor";;
        modify)      echo "keypad cursor modify";;
        kitty)       echo "keypad cursor kitty";;
        *)           echo "unknown set: ${1}" >&2; exit 2;;
    esac;
}


function main
{
    if (( ${#} < 3 )); then
        echo "usage: survey-terminal.sh DISPLAY DIRECTORY TERMINAL [SET ...]" \
            >&2;
        exit 2;
    fi;

    local number="${1}";
    local output="${2}";
    local terminal="${3}";
    local sets=("plain" "application" "modify" "kitty");
    local set;
    local modes;
    local xvfb;
    local manager;

    shift 3;
    if (( ${#} > 0 )); then
        sets=("${@}");
    fi;
    mkdir -p "${output}";

    Xvfb ":${number}" -screen 0 1600x1200x24 \
        > "${output}/xvfb-${number}.log" 2>&1 &
    xvfb=${!};
    export DISPLAY=":${number}";
    sleep 2;
    # This window manager has no key or mouse bindings of its own, so that
    # only the terminal decides what a key does.
    cat > "${output}/openbox-${number}.xml" <<'END'
<?xml version="1.0"?>
<openbox_config xmlns="http://openbox.org/3.4/rc">
  <desktops><number>1</number></desktops>
  <keyboard></keyboard>
  <mouse></mouse>
</openbox_config>
END
    openbox --config-file "${output}/openbox-${number}.xml" \
        > "${output}/openbox-${number}.log" 2>&1 &
    manager=${!};
    sleep 2;

    for set in "${sets[@]}"; do
        modes="$(modes_of "${set}")";
        # The modes are separate words on purpose.
        # shellcheck disable=SC2086
        python3 -I "${here}/keymatrix.py" "${here}/ttyprobe" \
            "${terminal} ${set}" "${output}/${terminal}-${set}.txt" \
            "${terminal}" "${font}" ${modes};
        echo "${terminal}: ${set} done";
    done;

    kill "${manager}";
    kill "${xvfb}";

    # The next run may use the same display number, so wait for the end.
    wait "${manager}" "${xvfb}" || true;
    sleep 1;
}


main "${@}";
