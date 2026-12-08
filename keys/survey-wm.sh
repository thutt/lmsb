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
# Run the key survey of lmsb's own window under window managers.  For each
# window manager a virtual X display (Xvfb) and a private home directory with
# no configuration are made, so the manager has its default key bindings; the
# manager is started, and keymatrix.py sends every key with every combination
# of Shift, Ctrl and Alt to keyprobe.  Usage:
#
#     survey-wm.sh DISPLAY-NUMBER OUTPUT-DIRECTORY WINDOW-MANAGER ...
#
# The results are in OUTPUT-DIRECTORY/WINDOW-MANAGER.txt.  The programs
# keyprobe (built from keyprobe.c) and keymatrix.py are used from the
# directory of this script.
#
set -o pipefail;
set -o nounset;
set -o errexit;

here="$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")";
readonly here;


# The default start script of herbstluftwm, which holds its key bindings.
function autostart_file
{
    echo "/etc/xdg/herbstluftwm/autostart";
}


# The command which starts a window manager, or nothing for an unknown name.
function command_of
{
    case "${1}" in
        openbox)      echo "openbox";;
        fluxbox)      echo "fluxbox";;
        icewm)        echo "icewm";;
        jwm)          echo "jwm";;
        i3)           echo "i3";;
        fvwm)         echo "fvwm";;
        awesome)      echo "awesome";;
        herbstluftwm) echo "herbstluftwm --autostart $(autostart_file)";;
        xfwm4)        echo "xfwm4 --compositor=off";;
        marco)        echo "marco --no-composite";;
        metacity)     echo "metacity --sm-disable";;
        mutter)       echo "mutter --x11";;
        kwin)         echo "kwin_x11";;
        twm)          echo "twm";;
        xfce4)        echo "startxfce4";;
        kde)          echo "startplasma-x11";;
        gnome)        echo "gnome-session";;
        *)            echo "";;
    esac;
}


# Wait until the window manager has taken over the display.  Managers which
# follow the EWMH standard announce themselves; for the others a fixed pause
# has to do.
function wait_for_manager
{
    local i;

    for (( i = 0; i < 30; i++ )); do
        if xprop -root _NET_SUPPORTING_WM_CHECK 2> /dev/null |
                grep -q 'window id'; then
            sleep 2;
            return 0;
        fi;
        sleep 1;
    done;
    sleep 3;
    return 0;
}


function run_one
{
    local number="${1}";
    local output="${2}";
    local manager="${3}";
    local command;
    local home_dir;
    local xvfb;
    local pid;
    local bus_pid;

    command="$(command_of "${manager}")";
    if [[ -z "${command}" ]]; then
        echo "survey-wm: unknown window manager ${manager}" >&2;
        return 1;
    fi;
    if ! command -v "${command%% *}" > /dev/null 2>&1; then
        echo "${manager}: not installed" | tee "${output}/${manager}.txt";
        return 0;
    fi;

    home_dir="$(mktemp -d -t survey-wm.XXXXXX)";
    Xvfb ":${number}" -screen 0 1600x1200x24 \
        > "${output}/xvfb-${number}.log" 2>&1 &
    xvfb=${!};
    export DISPLAY=":${number}";
    sleep 2;

    # A private home and no configuration: the manager has its own defaults.
    eval "$(HOME="${home_dir}" dbus-launch --sh-syntax)";
    bus_pid="${DBUS_SESSION_BUS_PID}";
    # twm asks the person to place each new window and holds the pointer
    # until it is done, unless it is told to place windows itself.
    if [[ "${manager}" == "twm" ]]; then
        echo "RandomPlacement" > "${home_dir}/.twmrc";
    fi;
    # i3 asks for a configuration file with a program of its own when it
    # finds none, and that program takes the keyboard.  The default file
    # which the package installs has the default key bindings.
    if [[ "${manager}" == "i3" ]]; then
        mkdir -p "${home_dir}/config/i3";
        cp /etc/i3/config "${home_dir}/config/i3/config";
    fi;
    # The command is split into words on purpose.
    # shellcheck disable=SC2086
    HOME="${home_dir}" XDG_CONFIG_HOME="${home_dir}/config" \
        XDG_CACHE_HOME="${home_dir}/cache" ${command} \
        > "${output}/${manager}.log" 2>&1 &
    pid=${!};
    wait_for_manager;
    # A whole session starts its panel, its daemons and its settings after
    # the window manager has taken over, and they take the keyboard for a
    # while.
    case "${manager}" in
        xfce4|kde|gnome) sleep 40;;
        *) ;;
    esac;

    # The survey stops after 50 minutes whatever happens.
    HOME="${home_dir}" timeout 3000 python3 -I "${here}/keymatrix.py" \
        "${here}/keyprobe" "${manager}" "${output}/${manager}.txt" || true;
    echo "${manager}: done";

    kill "${pid}" 2> /dev/null || true;
    kill "${bus_pid}" 2> /dev/null || true;
    kill "${xvfb}" 2> /dev/null || true;
    wait "${xvfb}" 2> /dev/null || true;
    sleep 1;
}


function main
{
    local number;
    local output;
    local manager;

    if (( ${#} < 3 )); then
        echo "usage: survey-wm.sh DISPLAY DIRECTORY WINDOW-MANAGER ..." >&2;
        exit 2;
    fi;
    number="${1}";
    output="${2}";
    shift 2;
    mkdir -p "${output}";

    for manager in "${@}"; do
        run_one "${number}" "${output}" "${manager}";
    done;
}


main "${@}";
