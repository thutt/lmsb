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

# A small IMAP and POP3 server for the tests of the mail code (item C32).  It
# listens on two ports of 127.0.0.1 (plain text, no TLS), keeps one mailbox of
# three messages and knows the commands which curl sends: for IMAP CAPABILITY,
# LOGIN, SELECT, LIST, FETCH and LOGOUT, for POP3 CAPA, USER, PASS, LIST, RETR
# and QUIT.  The account is tester with the password "s3cret pw".  It prints
# the two ports (IMAP first) on the first line of its output, appends a line
# for every command it got (without the password) to the file named by the
# first argument, and ends when its standard input is closed.  It never
# connects anywhere and never listens on another address.

import socketserver, sys, threading
LOG = sys.argv[1]
USER, PASS = "tester", "s3cret pw"
MAIL = [
    ("alice@example.org", "First one", "Mon, 1 Jan 2026",
     "Hello Bob,\r\nthe first body.\r\n"),
    ("carol@example.org", "Second one", "Tue, 2 Jan 2026",
     "Line A\r\n.dot line\r\nLine C\r\n"),
    ("dave@example.org", "Third one", "Wed, 3 Jan 2026",
     "Third body\r\n"),
]
lock = threading.Lock()
def note(text):
    with lock:
        with open(LOG, "a") as f:
            f.write(text + "\n")
def whole(i):
    s = MAIL[i]
    return ("From: %s\r\nSubject: %s\r\nDate: %s\r\n\r\n%s"
            % (s[0], s[1], s[2], s[3]))
def head(i):
    s = MAIL[i]
    return ("From: %s\r\nSubject: %s\r\nDate: %s\r\n\r\n"
            % (s[0], s[1], s[2]))
class Imap(socketserver.StreamRequestHandler):
    def out(self, text):
        self.wfile.write(text.encode("latin-1"))
    def handle(self):
        self.out("* OK test IMAP ready\r\n")
        authed = False
        for raw in self.rfile:
            line = raw.decode("latin-1").rstrip("\r\n")
            parts = line.split(" ", 2)
            if len(parts) < 2:
                continue
            tag, cmd = parts[0], parts[1].upper()
            rest = parts[2] if len(parts) > 2 else ""
            note("imap " + cmd + (" " + rest.split(" ")[0]
                                  if cmd in ("SELECT", "FETCH")
                                  else ""))
            if cmd == "CAPABILITY":
                self.out("* CAPABILITY IMAP4rev1\r\n")
            elif cmd == "LOGIN":
                args = rest.replace('"', "").split(" ", 1)
                if args == [USER, PASS]:
                    authed = True
                else:
                    self.out(tag + " NO LOGIN failed\r\n")
                    continue
            elif not authed:
                self.out(tag + " NO log in first\r\n")
                continue
            elif cmd == "SELECT":
                self.out("* %d EXISTS\r\n" % len(MAIL))
            elif cmd == "LIST":
                self.out('* LIST () "/" INBOX\r\n')
                self.out('* LIST () "/" Archive\r\n')
            elif cmd == "FETCH":
                first = rest.split(" ")[0]
                if first == "1:*" and "ENVELOPE" in rest:
                    for i in range(len(MAIL)):
                        m = MAIL[i]
                        user, _, host = m[0].partition("@")
                        self.out('* %d FETCH (FLAGS (\\Seen) ENVELOPE '
                                 '("%s" "%s" (("%s" NIL "%s" "%s")) NIL '
                                 'NIL NIL NIL NIL NIL))\r\n'
                                 % (i + 1, m[2], m[1], user.title(),
                                    user, host))
                elif first == "1:*":
                    for i in range(len(MAIL)):
                        h = head(i)[:-2]
                        self.out("* %d FETCH (FLAGS (\\Seen) "
                                 "BODY[HEADER.FIELDS (FROM SUBJECT"
                                 " DATE)] {%d}\r\n%s)\r\n"
                                 % (i + 1, len(h), h))
                elif first.isdigit() and 1 <= int(first) <= len(MAIL):
                    m = whole(int(first) - 1)
                    self.out("* %s FETCH (BODY[] {%d}\r\n%s)\r\n"
                             % (first, len(m), m))
                else:
                    self.out(tag + " NO no such message\r\n")
                    continue
            elif cmd == "LOGOUT":
                self.out("* BYE\r\n" + tag + " OK done\r\n")
                return
            self.out(tag + " OK " + cmd + " done\r\n")
class Pop(socketserver.StreamRequestHandler):
    def out(self, text):
        self.wfile.write(text.encode("latin-1"))
    def handle(self):
        self.out("+OK test POP3 ready\r\n")
        user = None
        authed = False
        for raw in self.rfile:
            line = raw.decode("latin-1").rstrip("\r\n")
            cmd, _, rest = line.partition(" ")
            cmd = cmd.upper()
            note("pop3 " + cmd + (" " + rest if cmd in
                                  ("RETR", "LIST") else ""))
            if cmd == "CAPA":
                self.out("+OK\r\nUSER\r\n.\r\n")
            elif cmd == "USER":
                user = rest
                self.out("+OK\r\n")
            elif cmd == "PASS":
                if (user, rest) == (USER, PASS):
                    authed = True
                    self.out("+OK logged in\r\n")
                else:
                    self.out("-ERR bad login\r\n")
            elif not authed:
                self.out("-ERR log in first\r\n")
            elif cmd == "LIST":
                self.out("+OK\r\n")
                for i in range(len(MAIL)):
                    self.out("%d %d\r\n" % (i + 1, len(whole(i))))
                self.out(".\r\n")
            elif cmd == "RETR":
                if rest.isdigit() and 1 <= int(rest) <= len(MAIL):
                    m = whole(int(rest) - 1)
                    m = m.replace("\r\n.", "\r\n..")
                    self.out("+OK\r\n" + m + ".\r\n")
                else:
                    self.out("-ERR no such message\r\n")
            elif cmd == "QUIT":
                self.out("+OK bye\r\n")
                return
            else:
                self.out("+OK\r\n")
class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True
imap = Server(("127.0.0.1", 0), Imap)
pop = Server(("127.0.0.1", 0), Pop)
for s in (imap, pop):
    threading.Thread(target=s.serve_forever, daemon=True).start()
print(imap.server_address[1], pop.server_address[1], flush=True)
sys.stdin.read()
