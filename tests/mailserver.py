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

# A small IMAP, POP3 and SMTP server for the tests of the mail code (items C32
# and C113).  It listens on three ports of 127.0.0.1 (plain text, no TLS),
# keeps one mailbox of three messages and knows the commands which curl sends:
# for IMAP CAPABILITY, LOGIN, SELECT, LIST, FETCH and LOGOUT, for POP3 CAPA,
# USER, PASS, LIST, RETR and QUIT, for SMTP EHLO, AUTH PLAIN, MAIL, RCPT, DATA
# and QUIT.  The account is tester with the password "s3cret pw".  It prints
# the three ports (IMAP, POP3, SMTP) on the first line of its output, appends
# a line for every command it got (without the password) to the file named by
# the first argument, writes the text of every message which SMTP got to the
# file named by the second argument (appended, the messages ended by a line
# "=====") and ends when its standard input is closed.  It never connects
# anywhere and never listens on another address.

import base64, socketserver, sys, threading
LOG = sys.argv[1]
SENT = sys.argv[2] if len(sys.argv) > 2 else LOG + ".sent"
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
class Smtp(socketserver.StreamRequestHandler):
    def out(self, text):
        self.wfile.write(text.encode("latin-1"))
    def handle(self):
        self.out("220 test SMTP ready\r\n")
        authed = False
        for raw in self.rfile:
            line = raw.decode("latin-1").rstrip("\r\n")
            cmd, _, rest = line.partition(" ")
            cmd = cmd.upper()
            if cmd == "AUTH":
                note("smtp AUTH " + rest.split(" ")[0])
            else:
                note("smtp " + cmd + (" " + rest if cmd in
                                      ("MAIL", "RCPT") else ""))
            if cmd in ("EHLO", "HELO"):
                self.out("250-test\r\n250 AUTH PLAIN\r\n")
            elif cmd == "AUTH":
                words = rest.split(" ")
                if len(words) < 2:
                    self.out("334 \r\n")
                    words.append(self.rfile.readline().decode(
                        "latin-1").strip())
                parts = base64.b64decode(words[1]).decode("latin-1")
                parts = parts.split("\0")
                if parts[-2:] == [USER, PASS]:
                    authed = True
                    self.out("235 ok\r\n")
                else:
                    self.out("535 bad login\r\n")
            elif not authed:
                self.out("530 log in first\r\n")
            elif cmd in ("MAIL", "RCPT", "RSET", "NOOP"):
                self.out("250 ok\r\n")
            elif cmd == "DATA":
                self.out("354 go on\r\n")
                lines = []
                for raw2 in self.rfile:
                    text = raw2.decode("latin-1")
                    if text.rstrip("\r\n") == ".":
                        break
                    if text.startswith(".."):
                        text = text[1:]
                    lines.append(text)
                note("smtp BODY %d" % len(lines))
                with lock:
                    with open(SENT, "a") as f:
                        f.write("".join(lines) + "=====\n")
                self.out("250 queued\r\n")
            elif cmd == "QUIT":
                self.out("221 bye\r\n")
                return
            else:
                self.out("250 ok\r\n")
class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True
imap = Server(("127.0.0.1", 0), Imap)
pop = Server(("127.0.0.1", 0), Pop)
smtp = Server(("127.0.0.1", 0), Smtp)
for s in (imap, pop, smtp):
    threading.Thread(target=s.serve_forever, daemon=True).start()
print(imap.server_address[1], pop.server_address[1],
      smtp.server_address[1], flush=True)
sys.stdin.read()
