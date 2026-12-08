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
# Show the characters which the editor lmsb may use, in a series of terminal
# programs and fonts, installing those which are not present.  Run
# "show-characters.sh help" for the commands.
#
set -o pipefail;
set -o nounset;
set -o errexit;

program="$(readlink -f "${BASH_SOURCE[0]}")";
readonly program;
readonly columns=80;
readonly rows=32;

# Terminals which belong to GNOME, KDE or MATE are left out, and so is ghostty.
readonly terminals=(xterm urxvt st xfce4-terminal lxterminal qterminal sakura
    terminator alacritty kitty);

# For each terminal: the program to run and the Debian packages it needs.
declare -r -A binary=(
    [xterm]=xterm [urxvt]=urxvt [st]=stterm
    [xfce4-terminal]=xfce4-terminal [lxterminal]=lxterminal
    [qterminal]=qterminal [sakura]=sakura
    [terminator]=terminator [alacritty]=alacritty [kitty]=kitty);
declare -r -A packages=(
    [xterm]="xterm"
    [urxvt]="rxvt-unicode"
    [st]="stterm"
    [xfce4-terminal]="xfce4-terminal dbus-daemon"
    [lxterminal]="lxterminal dbus-daemon"
    [qterminal]="qterminal"
    [sakura]="sakura"
    [terminator]="terminator dbus-daemon"
    [alacritty]="alacritty libgl1-mesa-dri libglx-mesa0 libegl1"
    [kitty]="kitty libgl1-mesa-dri libglx-mesa0 libegl1");

readonly fonts=("DejaVu Sans Mono" "Liberation Mono" "Noto Sans Mono"
    "Hack" "JetBrains Mono" "Fira Code" "Cascadia Mono" "Inconsolata"
    "Terminus (TTF)");
declare -r -A font_package=(
    ["DejaVu Sans Mono"]=fonts-dejavu-mono
    ["Liberation Mono"]=fonts-liberation
    ["Noto Sans Mono"]=fonts-noto-mono
    ["Hack"]=fonts-hack
    ["JetBrains Mono"]=fonts-jetbrains-mono
    ["Fira Code"]=fonts-firacode
    ["Cascadia Mono"]=fonts-cascadia-code
    ["Inconsolata"]=fonts-inconsolata
    ["Terminus (TTF)"]=fonts-terminus);

# Code page 437: the pictures of codes 01 to 1f, 7f, and 80 to ff.
readonly dos_low="263a 263b 2665 2666 2663 2660 2022 25d8 25cb 25d9 2642
    2640 266a 266b 263c 25ba 25c4 2195 203c 00b6 00a7 25ac 21a8 2191 2193
    2192 2190 221f 2194 25b2 25bc 2302";
readonly dos_high="
    00c7 00fc 00e9 00e2 00e4 00e0 00e5 00e7 00ea 00eb 00e8 00ef 00ee 00ec
    00c4 00c5 00c9 00e6 00c6 00f4 00f6 00f2 00fb 00f9 00ff 00d6 00dc 00a2
    00a3 00a5 20a7 0192 00e1 00ed 00f3 00fa 00f1 00d1 00aa 00ba 00bf 2310
    00ac 00bd 00bc 00a1 00ab 00bb 2591 2592 2593 2502 2524 2561 2562 2556
    2555 2563 2551 2557 255d 255c 255b 2510 2514 2534 252c 251c 2500 253c
    255e 255f 255a 2554 2569 2566 2560 2550 256c 2567 2568 2564 2565 2559
    2558 2552 2553 256b 256a 2518 250c 2588 2584 258c 2590 2580 03b1 00df
    0393 03c0 03a3 03c3 00b5 03c4 03a6 0398 03a9 03b4 221e 03c6 03b5 2229
    2261 00b1 2265 2264 2320 2321 00f7 2248 00b0 2219 00b7 221a 207f 00b2
    25a0 00a0";

# The VT100 special graphics set, in the order of the letters ` to ~.
readonly vt100_letters='`abcdefghijklmnopqrstuvwxyz{|}~';
readonly vt100_codes="25c6 2592 2409 240c 240d 240a 00b0 00b1 2424 240b
    2518 2510 250c 2514 253c 23ba 23bb 2500 23bc 23bd 251c 2524 2534 252c
    2502 2264 2265 03c0 2260 00a3 00b7";

# Other characters which the pages show.
readonly extra_codes="25cf 25c9 29bf 2713 2714 2611 2612 2610 2039 203a
    25b6 25c0 27e8 27e9 2582 2581 25b4 25be 25c2 25b8 25a1 00d7 2715
    256d 256e 2570 256f 250f 2513 2517 251b 2501 2503 2504 2506";

readonly page_names=("Font coverage" "Dialog characters"
    "Lines and boxes" "A mock editor screen" "Scroll bars and buttons"
    "VT100 special graphics" "The whole DOS set" "Reading program text");

work="";

function usage
{
    cat <<EOF
usage: show-characters.sh [-s SIZE] [COMMAND] [NAME ...]

  all [TERMINAL ...]    Install what is missing, then step through the
                        terminals.  This is the default, with all of them.
  run [TERMINAL ...]    Step through the terminals without installing.
  install [TERMINAL ...]
                        Install the missing terminals and all the fonts.
                        This uses sudo and apt-get.
  show [FONT]           Show the pages in the terminal you are using now.
  start TERMINAL FONT PROGRAM [ARGUMENT ...]
                        Run a program in one terminal and wait for it to
                        end.  The key survey uses this.
  list                  List the terminals and fonts, and what is present.
  help                  Show this text.

  -s SIZE               Font size in points (default 12).

Keys in a window opened by "run" or "all":
  space, Enter  next page            b  previous page
  t             next terminal        T  previous terminal
  f             next font            F  previous font
  q             quit

The page stays the same when the terminal or the font changes, so that they
can be compared.
EOF
}


function die
{
    echo "show-characters: ${*}" >&2;
    exit 1;
}


function have_font
{
    [[ -n "$(fc-list ":family=${1}" family 2>/dev/null)" ]];
}


function have_terminal
{
    command -v "${binary[${1}]}" >/dev/null 2>&1;
}


function check_names
{
    local name;

    for name in "${@}"; do
        if [[ -z "${binary[${name}]+set}" ]]; then
            die "unknown terminal: ${name}";
        fi;
    done;
}


function install_missing
{
    local name;
    local package;
    local wanted=();
    local failed=();

    command -v apt-get >/dev/null || die "apt-get is needed to install.";

    for name in "${@}"; do
        for package in ${packages[${name}]}; do
            wanted+=("${package}");
        done;
    done;
    wanted+=("fontconfig" "${font_package[@]}");

    local missing=();
    for package in $(printf '%s\n' "${wanted[@]}" | sort -u); do
        if ! dpkg-query -W -f='${Status}' "${package}" 2>/dev/null |
                grep -q 'ok installed'; then
            missing+=("${package}");
        fi;
    done;

    if (( ${#missing[@]} == 0 )); then
        echo "Everything needed is installed.";
        return;
    fi;

    echo "Installing: ${missing[*]}";
    sudo apt-get update;

    # Packages are installed one at a time, so that one which cannot be
    # installed does not stop the others.
    for package in "${missing[@]}"; do
        if ! sudo apt-get install -y --no-install-recommends "${package}"; then
            failed+=("${package}");
        fi;
    done;

    if (( ${#failed[@]} != 0 )); then
        echo "These packages could not be installed: ${failed[*]}";
    fi;
}


function list_all
{
    local name;
    local state;

    echo "Terminals:";
    for name in "${terminals[@]}"; do
        state="missing";
        if have_terminal "${name}"; then
            state="present";
        fi;
        printf '  %-16s %-8s %s\n' "${name}" "${state}" "${packages[${name}]}";
    done;

    echo "Fonts:";
    for name in "${fonts[@]}"; do
        state="missing";
        if have_font "${name}"; then
            state="present";
        fi;
        printf '  %-18s %-8s %s\n' "${name}" "${state}" \
            "${font_package[${name}]}";
    done;
}


# Print the character with the given hexadecimal code.
function ch
{
    printf '%b' "\\U${1}";
}


# Print the characters with the given codes, with no space between them.
function chs
{
    local code;

    for code in "${@}"; do
        ch "${code}";
    done;
}


# Print the character ${1} (a code) ${2} times.
function repeat
{
    local i;
    local c;

    c="$(ch "${1}")";
    for (( i = 0; i < ${2}; i++ )); do
        printf '%s' "${c}";
    done;
}


# Print a labelled row of candidates, each followed by a bar.  The bars line
# up when every character is one column wide.
function candidates
{
    local label="${1}";
    local code;

    shift;
    printf '  %-30s' "${label}";
    for code in "${@}"; do
        ch "${code}";
        printf '|    ';
    done;
    printf '\n  %-30s' "";
    for code in "${@}"; do
        printf '%-6s' "${code}";
    done;
    printf '\n';
}


function page_coverage
{
    local font="${1}";
    local ranges;
    local range;
    local code;
    local low;
    local high;
    local found;
    local missing=();
    local total=0;

    if [[ -z "${font}" ]]; then
        echo "No font was named, so coverage cannot be checked.";
        return;
    fi;
    if ! have_font "${font}"; then
        echo "The font \"${font}\" is not installed.";
        return;
    fi;

    ranges="$(fc-match -f '%{charset}' "${font}")";

    # The lists of codes are split into words on purpose.
    # shellcheck disable=SC2086
    for code in $(printf '%s\n' ${dos_low} ${dos_high} ${vt100_codes} \
                      ${extra_codes} | sort -u); do
        found=0;
        total=$(( total + 1 ));
        for range in ${ranges}; do
            low="${range%-*}";
            high="${range#*-}";
            if (( 16#${code} >= 16#${low} && 16#${code} <= 16#${high} )); then
                found=1;
                break;
            fi;
        done;
        if (( found == 0 )); then
            missing+=("${code}");
        fi;
    done;

    echo "Of ${total} characters used on these pages, the font itself lacks"
    echo "${#missing[@]}.  A terminal may borrow those from another font, or"
    echo "draw lines and blocks itself.";
    echo;

    local i=0;
    for code in "${missing[@]}"; do
        printf '  %s ' "${code}";
        ch "${code}";
        printf ' |';
        i=$(( i + 1 ));
        if (( i % 6 == 0 )); then
            printf '\n';
        fi;
        if (( i == 108 )); then
            printf '  ... and more.';
            break;
        fi;
    done;
    printf '\n';
}


function page_dialog
{
    echo "The bars should line up.  The first character of each row is the one";
    echo "BRIEF used under DOS.";
    echo;
    candidates "Selected radio button" 2022 25cf 25c9 29bf 00b7;
    candidates "Selected check box" 221a 2713 2714 2612 0058;
    candidates "Default button, left" 00ab 2039 25b6 27e8 007b;
    candidates "Default button, right" 00bb 203a 25c0 27e9 007d;
    candidates "Incremental search cursor" 2584 2582 2581 2588 2592;
    echo;
    echo "In use:";
    printf '  (%s) one  ( ) two      [%s] case  [ ] block\n' \
        "$(ch 2022)" "$(ch 221a)";
    printf '  (%s) one  ( ) two      [%s] case  [ ] block\n' \
        "$(ch 25cf)" "$(ch 2713)";
    printf '  %s OK %s   < Cancel >\n' "$(ch 00ab)" "$(ch 00bb)";
    printf '  %s OK %s   < Cancel >\n' "$(ch 25b6)" "$(ch 25c0)";
    printf '  I-search for: shells%s\n' "$(ch 2584)";
}


# Print a small box.  The arguments are a name and the codes of the top left,
# top, top right, side, bottom left and bottom right.
function box
{
    local name="${1}";

    printf '  '; ch "${2}"; repeat "${3}" 14; ch "${4}"; printf '\n';
    printf '  '; ch "${5}"; printf ' %-13s' "${name}"; ch "${5}"; printf '\n';
    printf '  '; ch "${6}"; repeat "${3}" 14; ch "${7}"; printf '\n';
}


function page_boxes
{
    paste -d ' ' <(box "Single" 250c 2500 2510 2502 2514 2518) \
                 <(box "Double" 2554 2550 2557 2551 255a 255d) \
                 <(box "Rounded" 256d 2500 256e 2502 2570 256f) \
                 <(box "Heavy" 250f 2501 2513 2503 2517 251b);
    echo;
    paste -d ' ' <(box "Double top" 2552 2550 2555 2502 2558 255b) \
                 <(box "Double sides" 2553 2500 2556 2551 2559 255c) \
                 <(box "Dashed" 250c 2504 2510 2506 2514 2518);
    echo;
    echo "Joints and crossings; every line should be unbroken.";
    printf '  '; chs 250c 2500 252c 2500 2510; printf '    ';
    chs 2554 2550 2566 2550 2557; printf '    ';
    chs 2552 2550 2564 2550 2555; printf '    ';
    chs 2553 2500 2565 2500 2556; printf '\n';
    printf '  '; chs 251c 2500 253c 2500 2524; printf '    ';
    chs 2560 2550 256c 2550 2563; printf '    ';
    chs 255e 2550 256a 2550 2561; printf '    ';
    chs 255f 2500 256b 2500 2562; printf '\n';
    printf '  '; chs 2514 2500 2534 2500 2518; printf '    ';
    chs 255a 2550 2569 2550 255d; printf '    ';
    chs 2558 2550 2567 2550 255b; printf '    ';
    chs 2559 2500 2568 2500 255c; printf '\n';
    echo;
    echo "Stacked vertical lines show gaps between rows:";
    local i;
    for (( i = 0; i < 4; i++ )); do
        printf '  '; chs 2502 0020 2551 0020 2503 0020 2588 0020 2592;
        printf '\n';
    done;
}


function page_screen
{
    local reverse=$'\033[7m';
    local normal=$'\033[0m';
    local i;

    # The first window is the current one and has a double border.
    printf '%s' "$(ch 2554)"; repeat 2550 28;
    printf '%s sample.c %s' "${reverse}" "${normal}"; repeat 2550 29;
    chs 25a0 2550 25b2 2557; printf '\n';
    local text=("int" "main (void)" "{" "    return 0;    /* O0 l1I| */"
        "}" "");
    local bar=(25b2 2588 2591 2591 2591 25bc);
    for (( i = 0; i < 6; i++ )); do
        ch 2551; printf '%-70s' "${text[${i}]}"; ch "${bar[${i}]}";
        printf '\n';
    done;
    ch 255a; ch 25c4; repeat 2588 8; repeat 2591 59; ch 25ba; repeat 2550 1;
    ch 255d; printf '\n';

    # The second window has a single border.
    ch 250c; repeat 2500 28; printf ' notes.txt '; repeat 2500 31; ch 2510;
    printf '\n';
    local dialog=("" "" "" "" "");
    dialog[0]="$(ch 2554)$(repeat 2550 30)$(ch 2557)";
    dialog[1]="$(ch 2551)  Search for: ${reverse}shells${normal}          "
    dialog[1]+="$(ch 2551)$(ch 2591)";
    dialog[2]="$(ch 2551)  [$(ch 221a)] case   ( ) block        "
    dialog[2]+="$(ch 2551)$(ch 2591)";
    dialog[3]="$(ch 2551)   $(ch 00ab) OK $(ch 00bb)    < Cancel >       "
    dialog[3]+="$(ch 2551)$(ch 2591)";
    dialog[4]="$(ch 255a)$(repeat 2550 30)$(ch 255d)$(ch 2591)";
    for (( i = 0; i < 5; i++ )); do
        ch 2502; printf '%20s' ""; printf '%s' "${dialog[${i}]}";
        if (( i == 0 )); then
            printf '%18s' "";
        else
            printf '%17s' "";
        fi;
        ch 2502; printf '\n';
    done;
    ch 2502; printf '%21s' ""; repeat 2591 32; printf '%17s' ""; ch 2502;
    printf '\n';
    ch 2514; repeat 2500 70; ch 2518; printf '\n';
    printf '%-52sLine: 4    Col: 5     10:24\n' "Search completed.";
}


function page_controls
{
    echo "Bars should line up.";
    echo;
    candidates "Arrows: up" 25b2 25b4 2191 005e;
    candidates "Arrows: down" 25bc 25be 2193 0076;
    candidates "Arrows: left" 25c4 25c2 2190 25c0;
    candidates "Arrows: right" 25ba 25b8 2192 25b6;
    candidates "Scroll thumb" 2588 25a0 2593;
    candidates "Scroll trough" 2591 2592 2502;
    candidates "Close button" 25a0 00d7 2715;
    candidates "Zoom button" 25b2 25a1 2195;
}


function page_vt100
{
    local i=0;
    local code;
    local letter;

    echo "Each entry: the VT100 letter, the character as the terminal's own";
    echo "VT100 mode draws it, and the same character sent as UTF-8.";
    echo "Some terminals have no VT100 mode when they use UTF-8.";
    echo;
    for code in ${vt100_codes}; do
        letter="${vt100_letters:${i}:1}";
        printf '    %s   \033(0%s\033(B|  ' "${letter}" "${letter}";
        ch "${code}";
        printf '|  %s    ' "${code}";
        i=$(( i + 1 ));
        if (( i % 3 == 0 )); then
            printf '\n';
        fi;
    done;
    printf '\n';
}


function page_dos
{
    local i=0;
    local code;
    local value;
    # The lists of codes are split into words on purpose.
    # shellcheck disable=SC2206
    local all=(${dos_low} ${dos_high});

    echo "Each DOS code (hexadecimal) and its character.  Bars should line up.";
    echo;
    for code in "${all[@]}"; do
        if (( i < 31 )); then
            value=$(( i + 1 ));
        elif (( i == 31 )); then
            value=127;
        else
            value=$(( i + 96 ));
        fi;
        printf ' %02x ' "${value}";
        ch "${code}";
        printf '|';
        i=$(( i + 1 ));
        if (( i % 13 == 0 )); then
            printf '\n';
        fi;
    done;
    printf '\n';
}


function page_text
{
    cat <<'EOF'
Look-alike characters:  0 O o D Q   1 l I i |   5 S   2 Z   8 B   rn m
Punctuation:            . , : ;   ' ` "   ( ) [ ] { } < >   - _ = + ~ ^
Joined by some fonts:   != == <= >= -> => && || /* */ // ++ -- ::

static int
count_words(const char *text)
{
    int words = 0;
    for (; *text != '\0'; ++text) {
        if (*text == ' ' && text[1] != ' ') {
            words += 1;    /* O0 l1I| {[()]} */
        }
    }
    return words;
}

abcdefghijklmnopqrstuvwxyz  ABCDEFGHIJKLMNOPQRSTUVWXYZ  0123456789
EOF
    printf 'plain  \033[1mbold\033[0m  \033[3mitalic\033[0m  ';
    printf '\033[4munderline\033[0m  \033[7mreverse\033[0m\n';
    printf '\033[37;44m white on blue \033[0m ';
    printf '\033[30;46m black on cyan \033[0m ';
    printf '\033[93;40m yellow on black \033[0m\n';
}


# Print one page.  The arguments are the page number, the terminal name (or
# nothing) and the font name (or nothing).
function page
{
    local number="${1}";
    local terminal="${2}";
    local font="${3}";

    printf '\033[H\033[2J';
    printf '%s, page %d of %d.\nTerminal: %s.  Font: %s.\n\n' \
        "${page_names[${number}]}" "$(( number + 1 ))" \
        "${#page_names[@]}" "${terminal:-this one}" "${font:-its own}";

    case "${number}" in
        0) page_coverage "${font}";;
        1) page_dialog;;
        2) page_boxes;;
        3) page_screen;;
        4) page_controls;;
        5) page_vt100;;
        6) page_dos;;
        7) page_text;;
    esac;
}


function use_utf8
{
    if [[ "$(locale charmap 2>/dev/null)" != "UTF-8" ]]; then
        export LC_ALL=C.UTF-8;
    fi;
}


# Show pages until the user asks for something else.  The wish is written to
# the file ${action}, when that name is not empty.
function viewer
{
    local number="${1}";
    local terminal="${2}";
    local font="${3}";
    local action="${4}";
    local key;
    local wish;

    use_utf8;
    while true; do
        page "${number}" "${terminal}" "${font}";
        if [[ -n "${action}" ]]; then
            printf '\n[space/b page  t/T terminal  f/F font  q quit] ';
        else
            printf '\n[space/b page  q quit] ';
        fi;

        wish="";
        if ! IFS= read -r -s -n 1 key; then
            key="q";
        fi;
        case "${key}" in
            " "|"") number=$(( (number + 1) % ${#page_names[@]} ));;
            b)      number=$(( (number + ${#page_names[@]} - 1) %
                               ${#page_names[@]} ));;
            t)      wish="next-terminal";;
            T)      wish="previous-terminal";;
            f)      wish="next-font";;
            F)      wish="previous-font";;
            q)      wish="quit";;
        esac;

        if [[ -n "${wish}" ]]; then
            if [[ -n "${action}" ]]; then
                echo "${wish} ${number}" > "${action}";
                return;
            fi;
            if [[ "${wish}" == "quit" ]]; then
                printf '\n';
                return;
            fi;
        fi;
    done;
}


# Write the script ${1}, which runs the command in the other arguments.
function write_viewer_script
{
    local script="${1}";

    shift;
    {
        printf '#!/bin/bash\n';
        printf '# Copyright (c) 2026 Logic Magicians Software\n';
        printf '#\n';
        printf '# Run the viewer in a terminal.\n';
        printf '#\n';
        printf 'set -o pipefail;\nset -o nounset;\nset -o errexit;\n\n';
        printf 'exec';
        printf ' %q' "${@}";
        printf ';\n';
    } > "${script}";
    chmod +x "${script}";
}


# The program which "start" runs in the terminal instead of the viewer.
run_program=();

# Start one terminal showing the viewer, and wait until it has finished.
# Private configuration directories keep the user's own settings unchanged.
function launch
{
    local terminal="${1}";
    local font="${2}";
    local size="${3}";
    local number="${4}";
    local config="${work}/config";
    local title="b characters: ${terminal}, ${font}";
    local geometry="${columns}x${rows}";
    local inner="${work}/viewer.sh";
    local private=(env "XDG_CONFIG_HOME=${config}"
        "XDG_CACHE_HOME=${work}/cache");
    local session=(dbus-run-session --);

    rm -rf "${work:?}/config";
    mkdir -p "${config}";
    if (( ${#run_program[@]} != 0 )); then
        write_viewer_script "${inner}" "${run_program[@]}";
    else
        write_viewer_script "${inner}" "${program}" viewer "${number}" \
            "${terminal}" "${font}" "${work}/action" "${work}/started";
    fi;

    case "${terminal}" in
        xterm)
            xterm -u8 -fa "${font}" -fs "${size}" -geometry "${geometry}" \
                -T "${title}" -e "${inner}";;
        urxvt)
            urxvt -fn "xft:${font}:size=${size}" -geometry "${geometry}" \
                -title "${title}" -e "${inner}";;
        st)
            stterm -f "${font}:size=${size}" -g "${geometry}" \
                -t "${title}" -e "${inner}";;
        xfce4-terminal)
            "${private[@]}" "${session[@]}" xfce4-terminal --disable-server \
                --font="${font} ${size}" --geometry="${geometry}" \
                --title="${title}" -x "${inner}";;
        lxterminal)
            mkdir -p "${config}/lxterminal";
            printf '[general]\nfontname=%s %s\n' "${font}" "${size}" \
                > "${config}/lxterminal/lxterminal.conf";
            "${private[@]}" "${session[@]}" lxterminal --no-remote \
                --geometry="${geometry}" --title="${title}" \
                -e "${inner}";;
        qterminal)
            mkdir -p "${config}/qterminal.org";
            cat > "${config}/qterminal.org/qterminal.ini" <<EOF
[General]
fontFamily=${font}
fontSize=${size}
AskOnExit=false
EOF
            "${private[@]}" qterminal --geometry 900x700+0+0 \
                -e "${inner}";;
        sakura)
            mkdir -p "${config}/sakura";
            printf '[sakura]\nfont=%s %s\n' "${font}" "${size}" \
                > "${config}/sakura/sakura.conf";
            "${private[@]}" sakura -c "${columns}" -r "${rows}" \
                -t "${title}" -x "${inner}";;
        terminator)
            mkdir -p "${config}/terminator";
            cat > "${config}/terminator/config" <<EOF
[profiles]
  [[default]]
    use_system_font = False
    font = ${font} ${size}
    scrollbar_position = hidden
EOF
            "${private[@]}" "${session[@]}" terminator --no-dbus \
                --geometry=900x700 --title="${title}" -x "${inner}";;
        alacritty)
            "${private[@]}" alacritty -o "font.normal.family=\"${font}\"" \
                -o "font.size=${size}" \
                -o "window.dimensions={columns=${columns},lines=${rows}}" \
                --title "${title}" -e "${inner}";;
        kitty)
            kitty --config NONE -o "font_family=${font}" \
                -o "font_size=${size}" -o remember_window_size=no \
                -o "initial_window_width=${columns}c" \
                -o "initial_window_height=${rows}c" \
                --title "${title}" "${inner}";;
    esac;
}


function run_terminals
{
    local size="${1}";
    shift;
    local chosen=();
    local name;
    local available=();

    if [[ -z "${DISPLAY-}" ]]; then
        die "there is no display: DISPLAY is not set.";
    fi;

    for name in "${@}"; do
        if ! have_terminal "${name}"; then
            echo "Skipping ${name}: it is not installed.";
        else
            chosen+=("${name}");
        fi;
    done;
    (( ${#chosen[@]} != 0 )) || die "there is no terminal to run.";

    for name in "${fonts[@]}"; do
        if have_font "${name}"; then
            available+=("${name}");
        fi;
    done;
    (( ${#available[@]} != 0 )) || die "none of the fonts is installed.";

    # A forwarded display cannot use the graphics hardware of this machine.
    if [[ "${DISPLAY-}" == localhost:* ]]; then
        export LIBGL_ALWAYS_SOFTWARE=1;
    fi;

    work="$(mktemp -d -t show-characters.XXXXXX)";
    trap 'rm -rf "${work:?}"' EXIT;

    local t=0;
    local f=0;
    local number=0;
    local step=1;
    local failures=0;
    local wish;
    local status;

    while true; do
        echo "${chosen[${t}]} with ${available[${f}]} ...";
        rm -f "${work}/action" "${work}/started";
        status=0;
        launch "${chosen[${t}]}" "${available[${f}]}" "${size}" "${number}" \
            > "${work}/log" 2>&1 || status=${?};

        if [[ ! -e "${work}/started" ]]; then
            echo "  It did not start (status ${status}).  Its last messages:";
            tail -n 5 "${work}/log" | sed 's/^/    /';
            failures=$(( failures + 1 ));
            if (( failures >= ${#chosen[@]} )); then
                die "no terminal could be started.";
            fi;
            t=$(( (t + step + ${#chosen[@]}) % ${#chosen[@]} ));
            continue;
        fi;
        failures=0;

        if [[ ! -e "${work}/action" ]]; then
            echo "  The window was closed; moving to the next terminal.";
            wish="next-terminal";
        else
            read -r wish number < "${work}/action";
        fi;

        case "${wish}" in
            next-terminal)
                step=1;
                t=$(( (t + 1) % ${#chosen[@]} ));;
            previous-terminal)
                step=-1;
                t=$(( (t + ${#chosen[@]} - 1) % ${#chosen[@]} ));;
            next-font)
                f=$(( (f + 1) % ${#available[@]} ));;
            previous-font)
                f=$(( (f + ${#available[@]} - 1) % ${#available[@]} ));;
            quit)
                break;;
        esac;
    done;
}


function main
{
    local size=12;
    local option;

    while getopts "s:h" option; do
        case "${option}" in
            s) size="${OPTARG}";;
            h) usage; return;;
            *) usage >&2; exit 2;;
        esac;
    done;
    shift $(( OPTIND - 1 ));
    [[ "${size}" =~ ^[0-9]+$ ]] || die "the size must be a number.";

    local command="${1:-all}";
    if (( ${#} > 0 )); then
        shift;
    fi;
    local names=("${@}");
    if (( ${#names[@]} == 0 )); then
        names=("${terminals[@]}");
    fi;

    case "${command}" in
        all)
            check_names "${names[@]}";
            install_missing "${names[@]}";
            run_terminals "${size}" "${names[@]}";;
        run)
            check_names "${names[@]}";
            run_terminals "${size}" "${names[@]}";;
        install)
            check_names "${names[@]}";
            install_missing "${names[@]}";;
        show)
            viewer 0 "" "${1-}" "";;
        start)
            # Run a program in a terminal: start TERMINAL FONT PROGRAM ...
            (( ${#} >= 3 )) || die "start needs TERMINAL FONT PROGRAM.";
            check_names "${1}";
            have_terminal "${1}" || die "${1} is not installed.";
            work="$(mktemp -d -t show-characters.XXXXXX)";
            run_program=("${@:3}");
            launch "${1}" "${2}" "${size}" 0;
            rm -rf "${work:?}";;
        list)
            list_all;;
        help)
            usage;;
        viewer)
            # This command is used inside the terminals which "run" starts.
            : > "${5}";
            viewer "${1}" "${2}" "${3}" "${4}";;
        *)
            usage >&2;
            exit 2;;
    esac;
}


main "${@}";
