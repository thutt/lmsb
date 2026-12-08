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
# Take a picture of every page of show-characters.sh in the given terminals
# with every installed font.  It runs on a virtual X display, and needs Xvfb,
# openbox, xdotool and ImageMagick.
#
#     capture-screenshots.sh DISPLAY-NUMBER OUTPUT-DIRECTORY TERMINAL ...
#
set -o pipefail;
set -o nounset;
set -o errexit;

program="$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/show-characters.sh";
readonly program;
readonly pages=8;


# Save a picture of the terminal's window in the file ${1}.
function grab
{
    local window;

    window="$(xdotool getactivewindow 2>/dev/null)" &&
        import -window "${window}" "${1}" 2>/dev/null;
}


function start_display
{
    Xvfb ":${1}" -screen 0 1600x1200x24 > "${2}/xvfb-${1}.log" 2>&1 &
    xvfb=${!};
    export DISPLAY=":${1}";
    sleep 2;
    openbox > "${2}/openbox-${1}.log" 2>&1 &
    manager=${!};
    sleep 2;
}


# The name of a font as part of a file name.
function file_name
{
    echo "${1}" | tr '[:upper:]' '[:lower:]' | tr -cd 'a-z0-9 ' | tr ' ' '-';
}


# Wait until the picture of the active window stops changing, then keep it.
# A difference as small as a blinking cursor is not counted as a change.
function picture
{
    local target="${1}";
    local previous="${1}.previous.png";
    local differing;
    local i;

    for (( i = 0; i < 15; i++ )); do
        sleep 1;
        grab "${target}" || continue;
        if [[ -e "${previous}" ]]; then
            differing="$(compare -metric AE "${previous}" "${target}" null: \
                2>&1)" || true;
            differing="${differing%% *}";
            if [[ "${differing}" =~ ^[0-9]+$ ]] &&
                    (( differing < 600 )); then
                rm -f "${previous:?}";
                return 0;
            fi;
        fi;
        cp "${target}" "${previous}";
    done;
    rm -f "${previous:?}";
    echo "unsettled: ${target}";
}


function installed_fonts
{
    "${program}" list | sed -n '/^Fonts:/,$p' | grep ' present ' |
        sed 's/^  //; s/ *present .*//';
}


function capture_terminal
{
    local terminal="${1}";
    local output="${2}";
    local fonts=();
    local font;
    local runner;
    local number;
    local name;

    mapfile -t fonts < <(installed_fonts);

    mkdir -p "${output}/${terminal}";
    "${program}" run "${terminal}" > "${output}/${terminal}.log" 2>&1 &
    runner=${!};
    sleep 6;

    for font in "${fonts[@]}"; do
        for (( number = 1; number <= pages; number++ )); do
            xdotool mousemove 800 600;
            name="$(file_name "${font}")-${number}.png";
            # Page 1 takes a while to work out the font's coverage.
            if (( number == 1 )); then
                sleep 3;
            fi;
            picture "${output}/${terminal}/${name}";
            xdotool key space;
        done;

        # The last space returned to page 1.  Now change the font.
        echo "${terminal}: ${font} done";
        sleep 1;
        xdotool key f;
        sleep 6;
    done;

    xdotool key q;
    sleep 4;
    if kill -0 "${runner}" 2>/dev/null; then
        echo "${terminal}: still running after q";
        kill "${runner}";
    fi;
}


function main
{
    if (( ${#} < 3 )); then
        echo "usage: capture-screenshots.sh DISPLAY DIRECTORY TERMINAL ..." >&2;
        exit 2;
    fi;

    local number="${1}";
    local output="${2}";
    local terminal;

    xvfb="";
    shift 2;
    mkdir -p "${output}";
    start_display "${number}" "${output}";

    for terminal in "${@}"; do
        capture_terminal "${terminal}" "${output}";
    done;

    kill "${manager}";
    if [[ -n "${xvfb}" ]]; then
        kill "${xvfb}";
    fi;
    echo "finished display ${number}";
}


main "${@}";
