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

# This program finds out which keys reach a client under the window manager or
# desktop which runs on the current X display.  It starts keyprobe, then sends
# every key with every combination of Shift, Control and Alt, as a keyboard
# would, and notes what keyprobe receives.  Usage:
#
#     python3 -I keymatrix.py KEYPROBE LABEL OUTPUT-FILE
#     python3 -I keymatrix.py TTYPROBE LABEL OUTPUT-FILE TERMINAL FONT \
#         [MODE ...]
#
# KEYPROBE is the compiled keyprobe program, LABEL names the environment in the
# results, and OUTPUT-FILE receives one line for each test.  With a TERMINAL,
# the program is ttyprobe, which runs in that terminal with the given FONT and
# MODEs (see ttyprobe.c), and the results are the bytes which arrive.  The
# display is taken from DISPLAY.  The keys are sent with the XTEST extension,
# so that the window manager sees them as it sees real keys, and its own
# bindings apply.
#
# The keycodes are those of the "evdev" keyboard of X, which Xvfb and every
# normal desktop use.

import ctypes
import os
import subprocess
import sys
import time

# Pressing these keys must never reach a client twice, so the keycodes of the
# modifiers are kept apart.
SHIFT = 50
CONTROL = 37
ALT = 64
CANARY = 53
NUM_LOCK = 77

MODIFIERS = [("Shift", SHIFT, 0x01), ("Ctrl", CONTROL, 0x04),
             ("Alt", ALT, 0x08)]

LETTERS = "qwertyuiop"
KEYS = []


def add_row(codes, names):
    for code, name in zip(codes, names):
        KEYS.append((name, code, "main"))


add_row(range(24, 34), list("qwertyuiop"))
add_row(range(38, 47), list("asdfghjkl"))
add_row(range(52, 59), list("zxcvbnm"))
add_row(range(10, 20), list("1234567890"))
add_row([20, 21, 34, 35, 47, 48, 49, 51, 59, 60, 61],
        ["minus", "equal", "bracketleft", "bracketright", "semicolon",
         "apostrophe", "grave", "backslash", "comma", "period", "slash"])
add_row([23, 36, 22, 9, 65], ["Tab", "Return", "BackSpace", "Escape", "space"])
add_row(list(range(67, 77)) + [95, 96],
        ["F%d" % n for n in range(1, 13)])

for code, name in [(111, "Up"), (116, "Down"), (113, "Left"), (114, "Right"),
                   (110, "Home"), (115, "End"), (112, "Prior"), (117, "Next"),
                   (118, "Insert"), (119, "Delete")]:
    KEYS.append((name, code, "edit"))

KEYPAD = [(name, code, "keypad") for code, name in
          [(79, "KP_7"), (80, "KP_8"), (81, "KP_9"), (83, "KP_4"),
           (84, "KP_5"), (85, "KP_6"), (87, "KP_1"), (88, "KP_2"),
           (89, "KP_3"), (90, "KP_0"), (91, "KP_Decimal"),
           (104, "KP_Enter"), (106, "KP_Divide"), (63, "KP_Multiply"),
           (82, "KP_Subtract"), (86, "KP_Add")]]

# Keys which are tested alone, to find a window manager that acts on them.
ALONE = [("Shift_L", SHIFT, "modifier"), ("Control_L", CONTROL, "modifier"),
         ("Alt_L", ALT, "modifier"), ("Alt_R", 108, "modifier"),
         ("Super_L", 133, "modifier"), ("Menu", 135, "modifier")]

x11 = ctypes.CDLL("libX11.so.6")
xtst = ctypes.CDLL("libXtst.so.6")
x11.XOpenDisplay.restype = ctypes.c_void_p
x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
x11.XFlush.argtypes = [ctypes.c_void_p]
x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint,
                                   ctypes.c_int, ctypes.c_ulong]


class Environment:
    def __init__(self, probe, label, output, terminal=None):
        self.display = x11.XOpenDisplay(None)
        if not self.display:
            sys.exit("keymatrix: cannot open the display")
        self.probe_path = probe
        self.label = label
        self.output = open(output, "w", encoding="ascii")
        self.process = None
        self.window = None
        self.log = None
        self.read_at = 0
        self.known = set()
        self.terminal = terminal
        self.count = 0

    def say(self, text):
        self.output.write(text + "\n")
        self.output.flush()

    def command(self, *words):
        done = subprocess.run(words, capture_output=True, text=True,
                              timeout=30, check=False)
        return done.stdout

    def key(self, code, press):
        xtst.XTestFakeKeyEvent(self.display, code, 1 if press else 0, 0)
        x11.XFlush(self.display)
        time.sleep(0.01)

    def start_terminal(self):
        name = "%s.probe" % self.output.name
        here = os.path.dirname(os.path.abspath(__file__))
        program = os.path.join(here, "..", "terminals", "show-characters.sh")
        self.log = open(name, "w", encoding="ascii")
        self.log.close()
        self.process = subprocess.Popen(
            [program, "start", self.terminal[0], self.terminal[1],
             self.probe_path, "-o", name] + self.terminal[2:],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.read_at = 0
        for _ in range(200):
            time.sleep(0.1)
            if any(line == "# ready" for line in self.lines()):
                time.sleep(1.0)
                self.window = self.command(
                    "xdotool", "getactivewindow").strip()
                return self.window != ""
        return False

    def start_probe(self):
        if self.terminal is not None:
            return self.start_terminal()
        self.log = open("%s.probe" % self.output.name, "w",
                        encoding="ascii")
        self.process = subprocess.Popen([self.probe_path],
                                        stdout=self.log)
        self.read_at = 0
        for _ in range(100):
            time.sleep(0.1)
            for line in self.lines():
                if line.startswith("# keyprobe window"):
                    self.window = line.split()[3].rstrip(",")
                    time.sleep(1.0)
                    return True
        return False

    def lines(self):
        with open(self.log.name, encoding="latin-1") as reading:
            reading.seek(self.read_at)
            text = reading.read()
        done = text.rfind("\n") + 1
        self.read_at += done
        return text[:done].splitlines()

    def alive(self):
        return self.process is not None and self.process.poll() is None

    def clients(self):
        text = self.command("xprop", "-root", "_NET_CLIENT_LIST")
        if "#" not in text:
            return set()
        names = text.split("#", 1)[1].replace(",", " ").split()
        return set(names)

    def describe(self, window):
        text = self.command("xprop", "-id", window, "WM_CLASS")
        if "=" in text:
            return text.split("=", 1)[1].strip().replace('"', "")
        return window

    def stray_windows(self):
        found = []
        for window in self.clients() - self.known:
            if window == self.window or int(window, 16) == int(self.window):
                continue
            found.append(self.describe(window))
            self.command("xdotool", "windowkill", window)
        return found

    def focus(self):
        # Some combinations open a menu of the window manager (Alt+F1 in jwm)
        # which keeps the keyboard, so close it first.
        self.command("xdotool", "key", "Escape")
        # Some combinations move the window to another desktop, or switch
        # to another desktop, so bring both back to the first desktop.
        self.command("xdotool", "set_desktop_for_window", self.window, "0")
        self.command("xdotool", "set_desktop", "0")
        self.command("xdotool", "windowmap", self.window)
        self.command("xdotool", "windowraise", self.window)
        self.command("xdotool", "windowfocus", self.window)
        self.command("xdotool", "mousemove", "--window", self.window,
                     "120", "120", "click", "1")
        time.sleep(0.4)
        self.lines()

    def canary(self):
        self.lines()
        self.key(CANARY, True)
        self.key(CANARY, False)
        time.sleep(0.15)
        # The kitty keyboard protocol reports the key as "CSI 120 ; ... u",
        # which starts with these bytes.
        markers = ("bytes=78", "bytes=1b5b313230") \
            if self.terminal is not None else ("down code=%d " % CANARY,)
        return any(line.startswith(markers) for line in self.lines())

    def check_focus(self, suspicious):
        # The check costs time, so it is made after a key that did not arrive
        # and after every tenth test.
        self.count += 1
        if suspicious or self.count % 10 == 0:
            return self.ensure_focus()
        return True

    def restart(self):
        old = self.window
        if self.alive():
            self.process.terminate()
        if old:
            self.command("xdotool", "windowkill", old)
        time.sleep(1.0)
        self.start_probe()
        self.focus()
        self.known = self.clients()

    def ensure_focus(self):
        for _ in range(3):
            if not self.alive():
                self.restart()
            if self.canary():
                return True
            self.focus()
        if self.canary():
            return True
        self.restart()
        return self.canary()

    def send(self, mods, code):
        for _, modifier, _ in mods:
            self.key(modifier, True)
        self.key(code, True)
        self.key(code, False)
        for _, modifier, _ in reversed(mods):
            self.key(modifier, False)
        x11.XSync(self.display, 0)

    def test(self, name, code, group, mods):
        label = "+".join(m[0] for m in mods) or "-"
        expected = 0
        for _, _, bit in mods:
            expected |= bit
        self.lines()
        self.send(mods, code)
        time.sleep(0.12)
        seen = self.lines()
        stray = self.stray_windows()
        closed = not self.alive()
        downs = [line for line in seen if line.startswith("down code=%d "
                                                           % code)]
        if self.terminal is not None:
            data = [line for line in seen if line.startswith("bytes=")]
            closed = not self.alive()
            for _, modifier, _ in MODIFIERS:
                self.key(modifier, False)
            refocused = self.check_focus(not data or closed)
            self.say("%-16s %-12s %-9s %-10s %s"
                     % (label, name, group,
                        "closed" if closed else
                        ("bytes" if data else "swallowed"),
                        " ".join(line.split(" ")[0][6:] for line in data) +
                        (" opened: " + ", ".join(stray) if stray else "") +
                        ("" if refocused else " NO-FOCUS-AFTER")))
            return
        lost = [line for line in seen if line == "focus out"]
        result = "swallowed"
        detail = ""
        if downs:
            state = int(downs[0].split("state=")[1].split()[0], 16)
            if state & 0x0d == expected:
                result = "ok"
            else:
                result = "modifiers-changed"
                detail = "state 0x%04x instead of 0x%04x" % (state, expected)
        if closed:
            result = "closed-window"
        elif lost:
            detail += " focus-lost"
        if stray:
            detail += " opened: " + ", ".join(stray)
        for _, modifier, _ in MODIFIERS:
            self.key(modifier, False)
        if not self.check_focus(result != "ok"):
            detail += " NO-FOCUS-AFTER"
        self.say("%-16s %-12s %-9s %-18s %s"
                 % (label, name, group, result, detail.strip()))

    def run(self):
        if not self.start_probe():
            sys.exit("keymatrix: keyprobe did not start")
        self.say("environment %s" % self.label)
        self.say("window manager: %s" % self.window_manager())
        self.focus()
        self.known = self.clients()
        if not self.ensure_focus():
            self.say("no key reaches keyprobe at the start; stopping")
            return
        combos = [[]]
        for first in range(len(MODIFIERS)):
            combos.append([MODIFIERS[first]])
        combos += [[MODIFIERS[0], MODIFIERS[1]], [MODIFIERS[0], MODIFIERS[2]],
                   [MODIFIERS[1], MODIFIERS[2]],
                   [MODIFIERS[0], MODIFIERS[1], MODIFIERS[2]]]
        self.say("numlock off")
        for name, code, group in KEYS + KEYPAD:
            for mods in combos:
                self.test(name, code, group, mods)
        for name, code, group in ALONE:
            self.test(name, code, group, [])
        self.key(NUM_LOCK, True)
        self.key(NUM_LOCK, False)
        time.sleep(0.3)
        self.say("numlock on")
        for name, code, group in KEYPAD:
            for mods in combos:
                self.test(name, code, group, mods)
        self.key(NUM_LOCK, True)
        self.key(NUM_LOCK, False)
        self.say("end")
        if self.alive():
            self.process.terminate()

    def window_manager(self):
        text = self.command("xprop", "-root", "_NET_SUPPORTING_WM_CHECK")
        if "#" not in text:
            return "unknown (no EWMH check window)"
        check = text.rsplit(" ", 1)[1].strip()
        name = self.command("xprop", "-id", check, "_NET_WM_NAME")
        return name.split("=", 1)[1].strip().replace('"', "") \
            if "=" in name else "unnamed"


Environment(sys.argv[1], sys.argv[2], sys.argv[3],
            sys.argv[4:] if len(sys.argv) > 4 else None).run()
