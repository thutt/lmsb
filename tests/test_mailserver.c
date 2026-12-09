/* Copyright (c) 2026 Logic Magicians Software */
/*
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */


/*
 * Test of the mail module (macros/mail.cb) with a real curl against a real
 * server: the small IMAP and POP3 server of tests/mailserver.py on 127.0.0.1
 * (plain text; the account says "tls = none", which is only accepted for a
 * host on this computer).  The macros mail::list_mailbox and
 * mail::fetch_message run in an editor; the job of curl ends in the main loop,
 * which the test runs by hand, so the text arrives in a new scratch buffer
 * named by the message, and the buffer which was there is not touched.  The
 * password goes to curl as its standard input and is never in a message, in a
 * buffer or in the log of the server.  Nothing uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "mail_fixture.h"
#include "test_tmp.h"

#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>

static struct editor editor;
static char log_path[PATH_MAX * 2];
static char sent_path[PATH_MAX * 2];
static char last_text[1024];
static int last_is_error;


static void
write_file(const char *path, const char *text, int mode)
{
    FILE *stream = fopen(path, "w");

    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs(text, stream);
        fclose(stream);
    }
    CHECK(chmod(path, conv_uint(mode)) == 0);
}


static void
account(const char *name, const char *protocol, int port, const char *password)
{
    char path[PATH_MAX * 3];
    char text[512];

    snprintf(path, sizeof path, "%s/cfg/mail-%s", root, name);
    snprintf(text, sizeof text, "protocol = %s\nhost = 127.0.0.1\nport = %d\n"
             "user = tester\npassword = %s\ntls = none\n", protocol, port,
             password);
    write_file(path, text, 0600);
}


/* An account which has the SMTP server of the test: the keys of the sending
 * and, with a sender, the key from. */
static void
smtp_account(const char *name, int port, const char *password, int sender)
{
    char path[PATH_MAX * 3];
    char text[768];

    snprintf(path, sizeof path, "%s/cfg/mail-%s", root, name);
    snprintf(text, sizeof text, "protocol = imap\nhost = 127.0.0.1\n"
             "user = tester\npassword = %s\ntls = none\n"
             "smtp_host = 127.0.0.1\nsmtp_port = %d\nsmtp_protocol = smtp\n"
             "%s", password, port,
             sender != 0 ? "from = tester@example.org\n" : "");
    write_file(path, text, 0600);
}


/* Whether the name of the buffer is the text, or the text and the number
 * which the list of buffers adds to a name that is used already ("<2>"). */
static int
name_starts(const struct bufent *entry, const char *wanted)
{
    size_t length = strlen(wanted);

    return strncmp(entry->name, wanted, length) == 0 &&
        (entry->name[length] == '\0' || entry->name[length] == '<');
}


static int
text_has(const struct bufent *entry, const char *wanted)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(entry->buffer, &length);
    int found = 0;

    if (bytes != NULL) {
        char *copy = realloc(bytes, length + 1);

        if (copy != NULL) {
            copy[length] = '\0';
            found = strstr(copy, wanted) != NULL;
            bytes = copy;
        }
        free(bytes);
    }

    return found;
}


/* Run a macro and wait for the job.  Returns the number of buffers made. */
static size_t
run(const char *command)
{
    size_t before = bufferlist_count(&editor.buffers);

    macro_message_clear(editor.engine);
    editor_command(&editor, command);
    mail_run_loop(&editor);
    mail_take_message(&editor, last_text, sizeof last_text, &last_is_error);

    return bufferlist_count(&editor.buffers) - before;
}


static int
log_has(const char *wanted)
{
    FILE *stream = fopen(log_path, "r");
    char text[8192];
    size_t got = 0;

    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        fclose(stream);
    }
    text[got] = '\0';

    return strstr(text, wanted) != NULL;
}


static void
test_imap(void)
{
    struct bufent *old = editor.buffers.active;
    struct bufent *made;

    CHECK(buffer_insert(old->buffer, 0, 0, "mine", 4) == 0);
    CHECK(run("mail::list_mailbox \"imap\" \"INBOX\"") == 1);
    made = editor.buffers.active;
    CHECK(made != old);
    CHECK(strcmp(made->name, "mail imap INBOX") == 0);
    CHECK(made->scratch != 0);
    CHECK(text_has(made, "\"First one\"") != 0);
    CHECK(text_has(made, "\"Third one\"") != 0
          && text_has(made, "\"Second one\"") != 0);
    CHECK(text_has(made, "* 3 FETCH") != 0);
    CHECK(buffer_modified(made->buffer) == 0);
    CHECK(text_has(old, "mine") != 0 && buffer_modified(old->buffer) != 0);
    CHECK(log_has("imap LOGIN") != 0);
    CHECK(log_has("imap SELECT INBOX") != 0);
    CHECK(log_has("imap FETCH 1:*") != 0);

    CHECK(run("mail::fetch_message \"imap\" \"INBOX\" 2") == 1);
    made = editor.buffers.active;
    CHECK(name_starts(made, "mail imap INBOX message 2"));
    CHECK(text_has(made, "Subject: Second one") != 0);
    CHECK(text_has(made, "Line A\r\n.dot line\r\nLine C") != 0);
    CHECK(log_has("imap FETCH 2") != 0);

    /* No mailbox name lists the mailboxes of the account. */
    CHECK(run("mail::list_mailbox \"imap\" \"\"") == 1);
    CHECK(text_has(editor.buffers.active, "INBOX") != 0);
    CHECK(text_has(editor.buffers.active, "Archive") != 0);
    CHECK(log_has("imap LIST") != 0);

    /* A message which does not exist: an error and no buffer. */
    CHECK(run("mail::fetch_message \"imap\" \"INBOX\" 9") == 0);
    CHECK(last_is_error != 0);
}


static void
test_pop(void)
{
    struct bufent *made;

    CHECK(run("mail::list_mailbox \"pop\" \"\"") == 1);
    made = editor.buffers.active;
    CHECK(strcmp(made->name, "mail pop ") == 0);
    CHECK(text_has(made, "1 ") != 0 && text_has(made, "3 ") != 0);
    CHECK(log_has("pop3 USER") != 0 && log_has("pop3 PASS") != 0);
    CHECK(log_has("pop3 LIST") != 0);

    CHECK(run("mail::fetch_message \"pop\" \"\" 2") == 1);
    made = editor.buffers.active;
    CHECK(text_has(made, "Subject: Second one") != 0);
    CHECK(text_has(made, "Line C") != 0);
    CHECK(log_has("pop3 RETR 2") != 0);
    CHECK(run("mail::fetch_message \"pop\" \"\" 7") == 0);
    CHECK(last_is_error != 0);
}


/* Whether the line of the buffer (from 1) holds the text. */
static int
line_has(const struct bufent *entry, size_t line, const char *wanted)
{
    size_t length = 0;
    const char *text = buffer_line_text(entry->buffer, line - 1, &length);
    char copy[256];

    if (text == NULL || length >= sizeof copy) {
        return 0;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';

    return strstr(copy, wanted) != NULL;
}


/* Whether the text of the buffer is the text. */
static int
text_is(const struct bufent *entry, const char *wanted)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(entry->buffer, &length);
    int same = bytes != NULL && length == strlen(wanted) &&
        memcmp(bytes, wanted, length) == 0;

    free(bytes);

    return same;
}


/* Press a key and run the main loop until the jobs have ended. */
static void
press(const char *name)
{
    macro_message_clear(editor.engine);
    editor_key(&editor, name, "", 0);
    mail_run_loop(&editor);
    mail_take_message(&editor, last_text, sizeof last_text, &last_is_error);
}


static void
test_browse(void)
{
    struct bufent *list;
    struct bufent *made;
    char command[64];

    /* The list of an IMAP mailbox: one line for each message. */
    CHECK(run("mail_browse::browse_mailbox \"imap\" \"INBOX\"") == 1);
    list = editor.buffers.active;
    CHECK(name_starts(list, "mail imap INBOX"));
    CHECK(list->scratch != 0);
    CHECK(buffer_read_only(list->buffer) != 0);
    CHECK(buffer_modified(list->buffer) == 0);
    CHECK(buffer_line_count(list->buffer) == 3);
    CHECK(line_has(list, 1, "     1   Mon, 1 Jan 2026  Alice"
                   "                  First one"));
    CHECK(line_has(list, 2, "Carol"));
    CHECK(line_has(list, 3, "Third one"));
    CHECK(strstr(last_text, "3 messages") != NULL);
    CHECK(text_has(list, "\\Seen") == 0 && text_has(list, "FETCH") == 0);

    /* Enter opens the message of the line, headers first, no carriage
     * returns. */
    CHECK(run("goto_line 2") == 0);
    press("Enter");
    made = editor.buffers.active;
    CHECK(made != list);
    CHECK(name_starts(made, "mail imap INBOX message 2"));
    CHECK(buffer_read_only(made->buffer) != 0);
    CHECK(buffer_modified(made->buffer) == 0);
    CHECK(text_is(made, "From: carol@example.org\nDate: Tue, 2 Jan 2026\n"
                  "Subject: Second one\n\nLine A\n.dot line\nLine C\n"));
    CHECK(strstr(last_text, "Read ") != NULL && last_is_error == 0);

    /* Back in the list, the keypad Enter works too; a line which is not a
     * message gives a message and no buffer. */
    snprintf(command, sizeof command, "set_buffer %d", list->id);
    CHECK(run(command) == 0);
    CHECK(run("goto_line 3") == 0);
    press("Keypad-Enter");
    CHECK(name_starts(editor.buffers.active, "mail imap INBOX message 3"));
    CHECK(text_has(editor.buffers.active, "Subject: Third one\n\nThird body"));
    CHECK(run("mail_browse::open_key") == 0);
    CHECK(strstr(last_text, "not a list") != NULL);

    /* A direct request. */
    CHECK(run("mail_browse::read_message \"imap\" \"INBOX\" 1") == 1);
    CHECK(text_is(editor.buffers.active,
                  "From: alice@example.org\nDate: Mon, 1 Jan 2026\n"
                  "Subject: First one\n\nHello Bob,\nthe first body.\n"));
    CHECK(run("mail_browse::read_message \"imap\" \"INBOX\" 0") == 0);
    CHECK(strstr(last_text, "from 1 to") != NULL);
    CHECK(run("mail_browse::read_message \"imap\" \"INBOX\" 9") == 0);
    CHECK(last_is_error != 0);

    /* POP3: the number and the size, and a message. */
    CHECK(run("mail_browse::browse_mailbox \"pop\" \"\"") == 1);
    list = editor.buffers.active;
    CHECK(buffer_line_count(list->buffer) == 3);
    CHECK(line_has(list, 2, "     2 "));
    CHECK(line_has(list, 2, " bytes"));
    CHECK(run("goto_line 2") == 0);
    press("Enter");
    CHECK(text_has(editor.buffers.active, "Subject: Second one\n\nLine A"));

    /* A failure: the message of curl and no buffer. */
    CHECK(run("mail_browse::browse_mailbox \"wrong\" \"INBOX\"") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "mail wrong INBOX") != NULL);
}



/* The text of a file, or "" (at most 8 KiB). */
static const char *
file_text(const char *path)
{
    static char text[8192];
    FILE *stream = fopen(path, "rb");
    size_t got = 0;

    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        fclose(stream);
    }
    text[got] = '\0';

    return text;
}


/* Replace the text of the message which is being written. */
static void
set_message_text(const char *text)
{
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
}


/* The number of names in the temporary directory which begin with the
 * prefix. */
static int
count_names(const char *prefix)
{
    DIR *dir = opendir(root);
    struct dirent *entry;
    int count = 0;

    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, prefix, strlen(prefix)) == 0) {
            count++;
        }
    }
    closedir(dir);

    return count;
}


static void
test_send(void)
{
    const char *sent;

    /* Write and send a message: To, Cc and Bcc get it, Bcc is not in it. */
    CHECK(run("mail_send::compose_for \"smtp\"") == 1);
    CHECK(strcmp(editor.buffers.active->name, "mail compose") == 0);
    CHECK(text_has(editor.buffers.active, "To: \nCc: \nSubject: \n"));
    CHECK(buffer_modified(editor.buffer) == 0);
    set_message_text("To: Bob <bob@example.org>, carol@example.org\n"
                     "Cc: dave@example.org\nBcc: hidden@example.org\n"
                     "Subject: Hello there\n\nFirst line\n.dot line\nLast\n");
    CHECK(run("mail_send::send") == 0);
    CHECK(last_is_error == 0);
    CHECK(strstr(last_text, "mail smtp send: sent to 4 recipients") != NULL);
    CHECK(log_has("smtp AUTH PLAIN") != 0);
    CHECK(log_has("smtp MAIL FROM:<tester@example.org>") != 0);
    CHECK(log_has("smtp RCPT TO:<bob@example.org>") != 0);
    CHECK(log_has("smtp RCPT TO:<carol@example.org>") != 0);
    CHECK(log_has("smtp RCPT TO:<dave@example.org>") != 0);
    CHECK(log_has("smtp RCPT TO:<hidden@example.org>") != 0);
    CHECK(log_has("smtp DATA") != 0);
    sent = file_text(sent_path);
    CHECK(strstr(sent, "From: tester@example.org\r\nTo: Bob <bob@example.org>,"
                  " carol@example.org\r\nCc: dave@example.org\r\n"
                  "Subject: Hello there\r\n") == sent);
    CHECK(strstr(sent, "Content-Transfer-Encoding: 8bit\r\n\r\n"
                 "First line\r\n.dot line\r\nLast\r\n=====") != NULL);
    CHECK(strstr(sent, "Bcc") == NULL && strstr(sent, "hidden") == NULL);
    CHECK(log_has("s3cret") == 0);
    CHECK(count_names("lmsb-mail-") == 0);

    /* The refusals which start nothing. */
    CHECK(run("mail_send::send_buffer \"smtpnofrom\"") == 0);
    CHECK(strstr(last_text, "no sender") != NULL && last_is_error != 0);
    set_message_text("To: \nSubject: none\n\nBody\n");
    CHECK(run("mail_send::send") == 0);
    CHECK(strstr(last_text, "no recipient") != NULL);
    set_message_text("To: bad address@example.org\n\nBody\n");
    CHECK(run("mail_send::send") == 0);
    CHECK(strstr(last_text, "not usable") != NULL);
    CHECK(run("mail_send::compose_for \"imap\"") == 1);
    set_message_text("To: bob@example.org\n\nBody\n");
    CHECK(run("mail_send::send") == 0);
    CHECK(strstr(last_text, "no smtp_host") != NULL);
    CHECK(count_names("lmsb-mail-") == 0);

    /* A wrong password: the error of curl, no secret, no file left. */
    CHECK(run("mail_send::compose_for \"smtpwrong\"") == 1);
    set_message_text("To: bob@example.org\n\nBody\n");
    CHECK(run("mail_send::send") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "mail smtpwrong send") != NULL);
    CHECK(strstr(last_text, "s3cret") == NULL);
    CHECK(strstr(last_text, "not the password") == NULL);
    CHECK(count_names("lmsb-mail-") == 0);
}

static void
test_failures(void)
{
    CHECK(run("mail::list_mailbox \"wrong\" \"INBOX\"") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "s3cret") == NULL);
    CHECK(strstr(last_text, "wrong") == NULL ||
          strstr(last_text, "password") == NULL);
    CHECK(run("mail::fetch_message \"wrongpop\" \"\" 1") == 0);
    CHECK(last_is_error != 0);
    CHECK(run("mail::list_mailbox \"nosuch\" \"INBOX\"") == 0);
    CHECK(strstr(last_text, "no account file") != NULL ||
          strstr(last_text, "There is no account file") != NULL);
    CHECK(log_has("s3cret") == 0);

    /* tls = none is refused for a host which is not on this computer. */
    {
        char path[PATH_MAX * 3];

        snprintf(path, sizeof path, "%s/cfg/mail-remote", root);
        write_file(path, "host = mail.example.com\nuser = u\npassword = p\n"
                   "tls = none\n", 0600);
        CHECK(run("mail::list_mailbox \"remote\" \"INBOX\"") == 0);
        CHECK(strstr(last_text, "tls") != NULL);
    }
}


int
main(void)
{
    char script[PATH_MAX * 3];
    char path[PATH_MAX * 3];
    int in_pipe[2];
    int out_pipe[2];
    pid_t server;
    int status;
    int imap_port = 0;
    int pop_port = 0;
    int smtp_port = 0;

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("mailsrv") != 0) {
        return 1;
    }
    if (access("/usr/bin/curl", X_OK) != 0 && access("/bin/curl", X_OK) != 0) {
        printf("test_mailserver: curl is missing; skipped.\n");
        tmp_remove_tree(root);

        return 0;
    }
    snprintf(path, sizeof path, "%s/cfg", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/cfg/config", root);
    setenv("LMSB_CONFIG", path, 1);
    setenv("TMPDIR", root, 1);
    snprintf(log_path, sizeof log_path, "%s/server.log", root);
    snprintf(sent_path, sizeof sent_path, "%s/sent.txt", root);
    snprintf(script, sizeof script, "%s/../tests/mailserver.py",
             LMSB_MACROS_SOURCE);
    CHECK(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
    server = fork();
    CHECK(server >= 0);
    if (server == 0) {
        close(in_pipe[1]);
        close(out_pipe[0]);
        dup2(in_pipe[0], 0);
        dup2(out_pipe[1], 1);
        execlp("python3", "python3", "-I", script, log_path, sent_path,
               (char *) NULL);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    {
        char line[64];
        ssize_t n = read(out_pipe[0], line, sizeof line - 1);

        line[n > 0 ? n : 0] = '\0';
        CHECK(sscanf(line, "%d %d %d", &imap_port, &pop_port,
                     &smtp_port) == 3);
    }
    if (imap_port > 0 && pop_port > 0) {
        CHECK(editor_init(&editor, 80, 10) == 0);
        mail_load_module(&editor);
        account("imap", "imap", imap_port, "s3cret pw");
        account("pop", "pop3", pop_port, "s3cret pw");
        account("wrong", "imap", imap_port, "not the password");
        account("wrongpop", "pop3", pop_port, "not the password");
        smtp_account("smtp", smtp_port, "s3cret pw", 1);
        smtp_account("smtpnofrom", smtp_port, "s3cret pw", 0);
        smtp_account("smtpwrong", smtp_port, "not the password", 1);
        test_imap();
        test_pop();
        test_browse();
        test_send();
        test_failures();
        editor_free(&editor);
    }
    close(in_pipe[1]);
    kill(server, SIGTERM);
    waitpid(server, &status, 0);
    close(out_pipe[0]);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_mailserver: all checks passed\n");

    return 0;
}
