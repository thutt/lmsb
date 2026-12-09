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
 * Unit test of the mail module (macros/mail.cb) against a FAKE curl, a shell
 * script which the test puts first on the PATH.  The fake records its
 * arguments and the configuration which the module wrote to its standard
 * input, and answers by the address in it.  What is checked: the account file
 * (mode 0600, keys, errors), the text of the configuration for IMAP and POP3
 * (listing and fetching), that no secret is on the command line, in a
 * message or in the buffer, that no file is made for the secret, the way the
 * configuration directory is found, and the errors of the program.  Nothing
 * uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "mail_fixture.h"
#include "test_tmp.h"

#include <signal.h>

static char bin[PATH_MAX * 2];
static char tmp[PATH_MAX * 2];
static char accounts[PATH_MAX * 2];
static char fake_log[PATH_MAX * 2];
static char original_path[32768];
static char last_text[1024];
static int last_is_error;
static struct editor editor;


static const char fake_curl[] =
    "#!/bin/sh\n"
    "# The fake curl of the test.\n"
    "echo \"$*\" > \"${FAKE_LOG}.args\"\n"
    "cfg=\"${FAKE_LOG}.cfg\"\n"
    "cat > \"${cfg}\"\n"
    "url=$(grep '^url' \"${cfg}\")\n"
    "file=$(sed -n 's/^upload-file = \"\\(.*\\)\"$/\\1/p' \"${cfg}\")\n"
    "if [ -n \"${file}\" ]; then\n"
    "    cp \"${file}\" \"${FAKE_LOG}.msg\"\n"
    "    stat -c '%a' \"$(dirname \"${file}\")\" > \"${FAKE_LOG}.dirmode\"\n"
    "fi\n"
    "case \"${url}\" in\n"
    "    *login-fail*)\n"
    "        echo 'curl: (67) Access denied: LOGIN failed' >&2\n"
    "        exit 67 ;;\n"
    "    *big.example*)\n"
    "        i=1\n"
    "        while [ \"${i}\" -le 2000 ]; do\n"
    "            printf '* %d FETCH (FLAGS (\\\\Seen) ENVELOPE "
    "(\"Mon, 1 Jan 2026\" \"Subject %d\" "
    "((\"Name\" NIL \"user\" \"example.org\")) NIL))\\r\\n' "
    "\"${i}\" \"${i}\"\n"
    "            i=$((i + 1))\n"
    "        done ;;\n"
    "    *MAILINDEX=3*)\n"
    "        printf 'From: a@b\\r\\nSubject: three\\r\\n\\r\\n"
    "body 3\\r\\n' ;;\n"
    "    pop3*/3\\\"*|*://*/3\\\")\n"
    "        printf 'From: a@b\\r\\nSubject: pop\\r\\n\\r\\n"
    "body pop\\r\\n' ;;\n"
    "    *pop3*)\n"
    "        printf '1 1234\\r\\n2 99\\r\\n' ;;\n"
    "    *)\n"
    "        if grep -q '^request' \"${cfg}\"; then\n"
    "            printf '* 1 FETCH (FLAGS (\\\\Seen))\\r\\n'\n"
    "        else\n"
    "            printf '* LIST () \"/\" \"INBOX\"\\r\\n'\n"
    "        fi ;;\n"
    "esac\n";


static void
write_file(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");

    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs(text, stream);
        fclose(stream);
    }
}


/* The text of a file which the fake curl wrote (suffix ".args" or ".cfg"),
 * or an empty string.  The caller frees it. */
static char *
read_log(const char *suffix)
{
    char path[PATH_MAX * 4];
    FILE *stream;
    char *bytes = calloc(1, 65536);

    snprintf(path, sizeof path, "%s%s", fake_log, suffix);
    stream = fopen(path, "rb");
    if (stream != NULL) {
        size_t n = fread(bytes, 1, 65535, stream);

        bytes[n] = '\0';
        fclose(stream);
    }

    return bytes;
}


/* Forget what the fake curl wrote, so that a stale file is not read. */
static void
clear_log(void)
{
    char path[PATH_MAX * 4];

    snprintf(path, sizeof path, "%s.args", fake_log);
    unlink(path);
    snprintf(path, sizeof path, "%s.cfg", fake_log);
    unlink(path);
    snprintf(path, sizeof path, "%s.msg", fake_log);
    unlink(path);
    snprintf(path, sizeof path, "%s.dirmode", fake_log);
    unlink(path);
}


static int
log_exists(const char *suffix)
{
    char path[PATH_MAX * 4];

    snprintf(path, sizeof path, "%s%s", fake_log, suffix);

    return access(path, F_OK) == 0;
}


static void
account_file(const char *name, const char *text, mode_t mode)
{
    char path[PATH_MAX * 4];

    snprintf(path, sizeof path, "%s/mail-%s", accounts, name);
    unlink(path);
    write_file(path, text);
    CHECK(chmod(path, mode) == 0);
}


/* The text of the buffer which is shown. */
static int
buffer_is(const char *text, size_t length)
{
    size_t got = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &got);
    int same = got == length && (length == 0 || memcmp(bytes, text, got) == 0);

    free(bytes);

    return same;
}


/* Whether the line of the shown buffer (from 1) holds the text. */
static int
line_has(size_t line, const char *wanted)
{
    size_t length = 0;
    const char *text = buffer_line_text(editor.buffer, line - 1, &length);
    char copy[512];

    if (text == NULL || length >= sizeof copy) {
        return 0;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';

    return strstr(copy, wanted) != NULL;
}


/* The number of names in the directory which begin with the prefix. */
static int
count_matching(const char *directory, const char *prefix)
{
    DIR *dir = opendir(directory);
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


/* Run a command of the module, wait for the job and take the last message.
 * Returns the number of buffers which the command made. */
static size_t
run(const char *command)
{
    size_t before = bufferlist_count(&editor.buffers);

    clear_log();
    macro_message_clear(editor.engine);
    editor_command(&editor, command);
    mail_run_loop(&editor);
    mail_take_message(&editor, last_text, sizeof last_text, &last_is_error);

    return bufferlist_count(&editor.buffers) - before;
}


static size_t
list_of(const char *account, const char *mailbox)
{
    char command[512];

    snprintf(command, sizeof command, "mail::list_mailbox \"%s\" \"%s\"",
             account, mailbox);

    return run(command);
}


static size_t
fetch_of(const char *account, const char *mailbox, int number)
{
    char command[512];

    snprintf(command, sizeof command, "mail::fetch_message \"%s\" \"%s\" %d",
             account, mailbox, number);

    return run(command);
}


/* Write an account file with the fields which are not empty. */
static void
account_fields(const char *name, const char *protocol, const char *host,
               const char *port, const char *user, const char *password,
               const char *token)
{
    char text[2048];

    snprintf(text, sizeof text, "%s%s%s%s%s%s%s%s%s%s%s%s%s%s",
             protocol[0] != '\0' ? "protocol = " : "", protocol,
             protocol[0] != '\0' ? "\n" : "",
             host[0] != '\0' ? "host = " : "", host,
             host[0] != '\0' ? "\n" : "",
             port[0] != '\0' ? "port = " : "", port,
             port[0] != '\0' ? "\n" : "",
             user[0] != '\0' ? "user = " : "", user,
             user[0] != '\0' ? "\n" : "",
             password[0] != '\0' ? "password = " : "", password);
    if (password[0] != '\0') {
        strcat(text, "\n");
    }
    if (token[0] != '\0') {
        strcat(text, "token = ");
        strcat(text, token);
        strcat(text, "\n");
    }
    account_file(name, text, 0600);
}


/* The configuration which curl got, and whether it holds the text. */
static int
config_has(const char *wanted)
{
    char *cfg = read_log(".cfg");
    int found = strstr(cfg, wanted) != NULL;

    free(cfg);

    return found;
}


static void
test_account_file(void)
{
    /* A good file: comments, blanks, a carriage return, a space in the
     * password. */
    account_file("good", "# A comment.\n\n  protocol = imap  \n"
                 "host=imap.example.com\r\nport = 143\n"
                 "user = me@example.com\npassword = p w\n", 0600);
    CHECK(list_of("good", "INBOX") == 1);
    CHECK(last_is_error == 0);
    CHECK(config_has("url = \"imap://imap.example.com:143/INBOX\"\n"));
    CHECK(config_has("user = \"me@example.com:p w\"\n"));

    /* The protocol is imaps unless given; a token takes the place of the
     * password; a file which is only readable is good. */
    account_file("tok", "host = h\nuser = u\ntoken = abc.def\n", 0400);
    CHECK(list_of("tok", "INBOX") == 1);
    CHECK(config_has("url = \"imaps://h/INBOX\"\n"));
    CHECK(config_has("user = \"u\"\noauth2-bearer = \"abc.def\"\n"));

    /* The mode: no permission for group or others, not even to read. */
    account_file("open", "host = h\nuser = u\npassword = SECRETWORD\n", 0644);
    CHECK(list_of("open", "INBOX") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "mode 0600") != NULL);
    CHECK(strstr(last_text, "SECRETWORD") == NULL);
    CHECK(log_exists(".cfg") == 0);
    account_file("grp", "host = h\nuser = u\npassword = x\n", 0640);
    CHECK(list_of("grp", "INBOX") == 0 && last_is_error != 0);
    account_file("grpw", "host = h\nuser = u\npassword = x\n", 0620);
    CHECK(list_of("grpw", "INBOX") == 0 && last_is_error != 0);
    account_file("oth", "host = h\nuser = u\npassword = x\n", 0604);
    CHECK(list_of("oth", "INBOX") == 0 && last_is_error != 0);
    account_file("rw", "host = h\nuser = u\npassword = x\n", 0200);
    CHECK(list_of("rw", "INBOX") == 0 && last_is_error != 0);
    CHECK(log_exists(".cfg") == 0);

    /* Errors of the content; a secret is never in a message. */
    CHECK(list_of("absent", "INBOX") == 0);
    CHECK(strstr(last_text, "no account file") != NULL);
    account_file("nohost", "user = u\npassword = TOPSECRET\n", 0600);
    CHECK(list_of("nohost", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "host, user") != NULL);
    CHECK(strstr(last_text, "TOPSECRET") == NULL);
    account_file("nouser", "host = h\npassword = x\n", 0600);
    CHECK(list_of("nouser", "INBOX") == 0 && last_is_error != 0);
    account_file("nopass", "host = h\nuser = u\n", 0600);
    CHECK(list_of("nopass", "INBOX") == 0 && last_is_error != 0);
    account_file("badkey", "host = h\nuser = u\npassw0rd = LEAKED\n", 0600);
    CHECK(list_of("badkey", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "line 3") != NULL);
    CHECK(strstr(last_text, "LEAKED") == NULL);
    account_file("noequal", "host = h\nuser u\n", 0600);
    CHECK(list_of("noequal", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "line 2") != NULL);
    account_file("proto", "protocol = smtp\nhost = h\nuser = u\npassword = x\n",
                 0600);
    CHECK(list_of("proto", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "protocol is") != NULL);
    account_file("long", "host = h\nuser = u\npassword = "
                 "0123456789012345678901234567890123456789012345678901234567"
                 "8901234567890123456789012345678901234567890123456789012345"
                 "6789012345678901234567890123456789012345678901234567890123"
                 "4567890123456789012345678901234567890123456789012345678901"
                 "23456789012345678901234567890123456789\n", 0600);
    CHECK(list_of("long", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "line 3") != NULL);
    CHECK(log_exists(".cfg") == 0);

    /* tls = none only for a host on this computer. */
    account_file("nontls", "host = mail.example.com\nuser = u\npassword = x\n"
                 "tls = none\n", 0600);
    CHECK(list_of("nontls", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "tls is required") != NULL);
    account_file("local", "protocol = imap\nhost = 127.0.0.1\nuser = u\n"
                 "password = x\ntls = none\n", 0600);
    CHECK(list_of("local", "INBOX") == 1);
    CHECK(config_has("ssl-reqd") == 0);
    account_file("badtls", "host = localhost\nuser = u\npassword = x\n"
                 "tls = maybe\n", 0600);
    CHECK(list_of("badtls", "INBOX") == 0 && last_is_error != 0);

    /* The name of the account is a plain word. */
    account_file(".hidden", "host = h\nuser = u\npassword = x\n", 0600);
    CHECK(list_of(".hidden", "INBOX") == 0);
    CHECK(strstr(last_text, "not good") != NULL);
    CHECK(list_of("../good", "INBOX") == 0);
    CHECK(strstr(last_text, "not good") != NULL);
    CHECK(list_of("", "INBOX") == 0);
    CHECK(list_of("a b", "INBOX") == 0);
    CHECK(list_of("a/b", "INBOX") == 0);
    CHECK(strstr(last_text, "not good") != NULL);
    CHECK(log_exists(".cfg") == 0);

    /* A directory is no account. */
    {
        char path[PATH_MAX * 4];

        snprintf(path, sizeof path, "%s/mail-dir", accounts);
        CHECK(mkdir(path, 0700) == 0);
        CHECK(list_of("dir", "INBOX") == 0 && last_is_error != 0);
        CHECK(log_exists(".cfg") == 0);
    }
}


static void
test_config_text(void)
{
    /* IMAP list of the mailboxes, of one mailbox, fetch. */
    account_fields("c1", "imaps", "mail.example.com", "", "me",
                   "pa\"ss\\word", "");
    CHECK(list_of("c1", "") == 1);
    CHECK(config_has("url = \"imaps://mail.example.com/\"\n"));
    CHECK(config_has("user = \"me:pa\\\"ss\\\\word\"\n"));
    CHECK(config_has("request") == 0);
    CHECK(config_has("ssl-reqd") == 0);
    CHECK(config_has("fail\n"));
    CHECK(config_has("oauth2-bearer") == 0);
    CHECK(list_of("c1", "INBOX") == 1);
    CHECK(config_has("url = \"imaps://mail.example.com/INBOX\"\n"));
    CHECK(config_has("HEADER.FIELDS") == 0);
    CHECK(config_has("request = \"FETCH 1:* (FLAGS ENVELOPE)\"\n"));
    CHECK(fetch_of("c1", "INBOX", 12) == 1);
    CHECK(config_has("url = \"imaps://mail.example.com/INBOX;MAILINDEX=12\""
                     "\n"));
    CHECK(config_has("request") == 0);

    /* Mailbox names are made safe for an address. */
    CHECK(list_of("c1", "Sent Items/a&b?c;d") == 1);
    CHECK(config_has("/Sent%20Items/a%26b%3Fc%3Bd\""));
    CHECK(list_of("c1", "q\\\"uote") == 1);
    CHECK(config_has("q%22uote\""));

    /* A port; a plain protocol must change to TLS. */
    account_fields("c2", "imap", "mail.example.com", "143", "me", "x", "");
    CHECK(list_of("c2", "INBOX") == 1);
    CHECK(config_has("url = \"imap://mail.example.com:143/INBOX\""));
    CHECK(config_has("ssl-reqd\n"));

    /* POP3 has no mailbox name. */
    account_fields("c3", "pop3s", "mail.example.com", "", "me", "x", "");
    CHECK(list_of("c3", "ignored") == 1);
    CHECK(config_has("url = \"pop3s://mail.example.com/\"\n"));
    CHECK(config_has("request") == 0);
    CHECK(config_has("ssl-reqd") == 0);
    CHECK(fetch_of("c3", "ignored", 7) == 1);
    CHECK(config_has("url = \"pop3s://mail.example.com/7\"\n"));
    account_fields("c4", "pop3", "mail.example.com", "", "me", "x", "");
    CHECK(list_of("c4", "x") == 1);
    CHECK(config_has("ssl-reqd\n"));

    /* A token. */
    account_fields("c5", "imaps", "mail.example.com", "", "me", "pw", "tok.en");
    CHECK(list_of("c5", "INBOX") == 1);
    CHECK(config_has("user = \"me\"\noauth2-bearer = \"tok.en\"\n"));
    CHECK(config_has("pw") == 0);

    /* Things which are not safe: nothing is started. */
    account_fields("u1", "imaps", "evil.com/x\"y", "", "me", "x", "");
    CHECK(list_of("u1", "INBOX") == 0 && last_is_error != 0);
    CHECK(strstr(last_text, "not usable") != NULL);
    account_fields("u2", "imaps", "h", "14x", "me", "x", "");
    CHECK(list_of("u2", "INBOX") == 0 && last_is_error != 0);
    account_fields("u3", "imaps", "h", "", "me\001x", "x", "");
    CHECK(list_of("u3", "INBOX") == 0 && last_is_error != 0);
    account_fields("u4", "imaps", "h", "", "me\nurl = x", "x", "");
    CHECK(list_of("u4", "INBOX") == 0 && last_is_error != 0);
    CHECK(log_exists(".cfg") == 0);
}


static void
test_directory(void)
{
    char config[PATH_MAX * 4];
    char *home = getenv("HOME");
    char saved_home[PATH_MAX * 2];

    snprintf(saved_home, sizeof saved_home, "%s", home != NULL ? home : "");
    setenv("LMSB_CONFIG", "/etc/lmsb/conf", 1);
    CHECK(list_of("work", "INBOX") == 0);
    CHECK(strstr(last_text, "/etc/lmsb/mail-work") != NULL);
    unsetenv("LMSB_CONFIG");
    setenv("HOME", "/home/u", 1);
    CHECK(list_of("work", "INBOX") == 0);
    CHECK(strstr(last_text, "/home/u/.lmsb/mail-work") != NULL);
    unsetenv("HOME");
    CHECK(list_of("work", "INBOX") == 0);
    CHECK(strstr(last_text, "No configuration directory") != NULL);
    setenv("HOME", saved_home, 1);
    snprintf(config, sizeof config, "%s/config", accounts);
    setenv("LMSB_CONFIG", config, 1);
}


/* Wait for a mail job and look at what curl was given. */
static void
test_jobs(void)
{
    char *args;
    char *cfg;

    account_file("work", "protocol = imaps\nhost = mail.example.com\nuser = "
                 "me\npassword = HUNTER2\n", 0600);
    account_file("pop", "protocol = pop3s\nhost = pop.example.com\nuser = me"
                 "\npassword = HUNTER2\n", 0600);
    account_file("failing", "host = login-fail.example.com\nuser = me\n"
                 "password = HUNTER2\n", 0600);

    /* List of the mailboxes. */
    CHECK(list_of("work", "") == 1);
    CHECK(buffer_is("* LIST () \"/\" \"INBOX\"\r\n", 23));
    CHECK(last_is_error == 0);
    CHECK(strstr(last_text, "mail work") != NULL);
    CHECK(strstr(last_text, "HUNTER2") == NULL);
    CHECK(strcmp(editor.buffers.active->name, "mail work ") == 0);
    CHECK(editor.buffers.active->scratch != 0);
    CHECK(buffer_modified(editor.buffer) == 0);
    args = read_log(".args");
    CHECK_TEXT(args, "--config -\n");
    CHECK(strstr(args, "HUNTER2") == NULL && strstr(args, "mail.example") ==
          NULL);
    free(args);
    cfg = read_log(".cfg");
    CHECK(strstr(cfg, "user = \"me:HUNTER2\"") != NULL);
    free(cfg);

    /* No file is made for the secret: not in the temporary directory. */
    CHECK(count_matching(tmp, "") == 2);

    /* List of a mailbox. */
    CHECK(list_of("work", "INBOX") == 1);
    CHECK(buffer_is("* 1 FETCH (FLAGS (\\Seen))\r\n", 27));
    CHECK(strcmp(editor.buffers.active->name, "mail work INBOX") == 0);

    /* Fetch of one message. */
    CHECK(fetch_of("work", "INBOX", 3) == 1);
    CHECK(buffer_is("From: a@b\r\nSubject: three\r\n\r\nbody 3\r\n", 37));
    CHECK(strstr(last_text, "message 3") != NULL);
    CHECK(strcmp(editor.buffers.active->name, "mail work INBOX message 3") ==
          0);
    CHECK(strstr(buffer_line_text(editor.buffer, 1, NULL), "Subject: three")
          != NULL);

    /* POP3: the list and a message. */
    CHECK(list_of("pop", "") == 1);
    CHECK(buffer_is("1 1234\r\n2 99\r\n", 14));
    CHECK(fetch_of("pop", "", 3) == 1);
    CHECK(buffer_is("From: a@b\r\nSubject: pop\r\n\r\nbody pop\r\n", 37));

    /* A failure of the server: curl's words, no secret, no buffer. */
    CHECK(list_of("failing", "INBOX") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "Access denied") != NULL);
    CHECK(strstr(last_text, "HUNTER2") == NULL);
    CHECK(strstr(last_text, "mail failing INBOX") != NULL);

    /* Refusals which start nothing. */
    CHECK(fetch_of("work", "INBOX", 0) == 0);
    CHECK(strstr(last_text, "from 1 to") != NULL);
    CHECK(fetch_of("work", "INBOX", -4) == 0);
    CHECK(strstr(last_text, "from 1 to") != NULL);
    CHECK(fetch_of("work", "INBOX", 1000000001) == 0);
    CHECK(list_of("nobody", "INBOX") == 0);
    CHECK(log_exists(".cfg") == 0);
    CHECK(mail_jobs_busy(&editor) == 0);

    /* The program curl is not there. */
    {
        char dir[PATH_MAX * 4];

        snprintf(dir, sizeof dir, "%s/emptydir", root);
        mkdir(dir, 0700);
        setenv("PATH", dir, 1);
        CHECK(list_of("work", "INBOX") == 0);
        CHECK(last_is_error != 0);
        CHECK(strstr(last_text, "curl is not installed") != NULL);
        CHECK(strstr(last_text, "HUNTER2") == NULL);
        {
            char search[65536];

            snprintf(search, sizeof search, "%s:%s", bin, original_path);
            setenv("PATH", search, 1);
        }
    }
    CHECK(mail_jobs_busy(&editor) == 0);
    CHECK(count_matching(tmp, "") == 2);
}



/* A list of 2000 messages is made in the time which a handler has. */
static void
test_large_list(void)
{
    account_file("big", "host = big.example.com\nuser = me\npassword = x\n",
                 0600);
    CHECK(run("mail_browse::browse_mailbox \"big\" \"INBOX\"") == 1);
    CHECK(last_is_error == 0);
    CHECK(buffer_line_count(editor.buffer) == 2000);
    CHECK(line_has(2000, " 2000   Mon, 1 Jan 2026  Name"));
    CHECK(line_has(2000, "Subject 2000"));
}


/* Run a command of the module mail_send in the buffer which holds the text. */
static size_t
send_text(const char *account, const char *text)
{
    char command[512];

    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
    snprintf(command, sizeof command, "mail_send::send_buffer \"%s\"",
             account);

    return run(command);
}


static void
test_send(void)
{
    char *msg;
    char *cfg;
    char *mode;

    account_file("mx", "host = mail.example.com\nuser = me@example.com\n"
                 "password = HUNTER2\nsmtp_host = smtp.example.com\n", 0600);
    account_file("mx587", "host = mail.example.com\nuser = me\n"
                 "password = HUNTER2\nsmtp_host = smtp.example.com\n"
                 "smtp_port = 587\nsmtp_protocol = smtp\n"
                 "from = Me <me@example.com>\n", 0600);
    account_file("mxfail", "host = mail.example.com\nuser = me@example.com\n"
                 "password = HUNTER2\nsmtp_host = login-fail.example.com\n",
                 0600);
    account_file("mxtok", "host = mail.example.com\nuser = me@example.com\n"
                 "token = tok.en\nsmtp_host = smtp.example.com\n", 0600);

    /* The settings of curl for a message: the server, the sender (the user
     * name, as it is an address), the recipients, the credentials in the
     * input, the file in a directory which only the person can enter. */
    CHECK(send_text("mx", "To: a@example.org, B <b@example.org>\n"
                    "Cc: c@example.org\nSubject: Hi\n\nBody\n.dot\n") == 0);
    CHECK(last_is_error == 0);
    CHECK(strstr(last_text, "mail mx send: sent to 3 recipients") != NULL);
    CHECK(config_has("url = \"smtps://smtp.example.com\"\n"));
    CHECK(config_has("mail-from = \"<me@example.com>\"\n"));
    CHECK(config_has("mail-rcpt = \"<a@example.org>\"\n"
                     "mail-rcpt = \"<b@example.org>\"\n"
                     "mail-rcpt = \"<c@example.org>\"\n"));
    CHECK(config_has("user = \"me@example.com:HUNTER2\"\n"));
    CHECK(config_has("upload-file = \""));
    CHECK(config_has("/message\"\ncrlf\n"));
    CHECK(config_has("ssl-reqd") == 0);
    CHECK(config_has("HUNTER2") != 0);
    msg = read_log(".msg");
    CHECK_TEXT(msg, "From: me@example.com\n"
               "To: a@example.org, B <b@example.org>\n"
               "Cc: c@example.org\nSubject: Hi\n"
               "MIME-Version: 1.0\n"
               "Content-Type: text/plain; charset=UTF-8\n"
               "Content-Transfer-Encoding: 8bit\n\nBody\n.dot\n");
    free(msg);
    mode = read_log(".dirmode");
    CHECK(atoi(mode) == 700);
    free(mode);
    CHECK(count_matching(tmp, "") == 2);

    /* A port and a protocol which must change to TLS, a sender with a name,
     * the key from. */
    CHECK(send_text("mx587", "To: a@example.org\n\nBody\n") == 0);
    CHECK(config_has("url = \"smtp://smtp.example.com:587\"\n"));
    CHECK(config_has("ssl-reqd\n"));
    CHECK(config_has("mail-from = \"<me@example.com>\"\n"));
    msg = read_log(".msg");
    CHECK(strncmp(msg, "From: Me <me@example.com>\nTo: a@example.org\n", 42) ==
          0);
    free(msg);
    cfg = read_log(".args");
    CHECK_TEXT(cfg, "--config -\n");
    free(cfg);

    /* A token. */
    CHECK(send_text("mxtok", "To: a@example.org\n\nBody\n") == 0);
    CHECK(config_has("user = \"me@example.com\"\n"
                     "oauth2-bearer = \"tok.en\"\n"));

    /* A failure of the server: the words of curl, no secret, nothing left. */
    CHECK(send_text("mxfail", "To: a@example.org\n\nBody\n") == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "Access denied") != NULL);
    CHECK(strstr(last_text, "HUNTER2") == NULL);
    CHECK(count_matching(tmp, "") == 2);

    /* Refusals: nothing is started and nothing is left. */
    CHECK(send_text("mx", "To: \n\nBody\n") == 0);
    CHECK(strstr(last_text, "no recipient") != NULL);
    CHECK(send_text("mx", "To: a b@example.org\n\nBody\n") == 0);
    CHECK(strstr(last_text, "not usable") != NULL);
    CHECK(send_text("work", "To: a@example.org\n\nBody\n") == 0);
    CHECK(strstr(last_text, "no smtp_host") != NULL);
    CHECK(send_text("nobody", "To: a@example.org\n\nBody\n") == 0);
    CHECK(strstr(last_text, "no account file") != NULL);
    CHECK(log_exists(".cfg") == 0);
    CHECK(count_matching(tmp, "") == 2);
}

int
main(void)
{
    char script[PATH_MAX * 4];
    char config[PATH_MAX * 4];
    const char *old = getenv("PATH");
    char search[65536];

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("mail") != 0) {
        return 1;
    }
    snprintf(original_path, sizeof original_path, "%s",
             old != NULL ? old : "/usr/bin:/bin");
    snprintf(bin, sizeof bin, "%s/bin", root);
    snprintf(tmp, sizeof tmp, "%s/tmp", root);
    snprintf(accounts, sizeof accounts, "%s/accounts", root);
    snprintf(fake_log, sizeof fake_log, "%s/fake", root);
    CHECK(mkdir(bin, 0700) == 0);
    CHECK(mkdir(tmp, 0700) == 0);
    CHECK(mkdir(accounts, 0700) == 0);
    snprintf(script, sizeof script, "%s/curl", bin);
    write_file(script, fake_curl);
    CHECK(chmod(script, 0700) == 0);
    snprintf(search, sizeof search, "%s:%s", bin, original_path);
    setenv("PATH", search, 1);
    setenv("FAKE_LOG", fake_log, 1);
    setenv("TMPDIR", tmp, 1);
    snprintf(config, sizeof config, "%s/config", accounts);
    setenv("LMSB_CONFIG", config, 1);

    CHECK(editor_init(&editor, 80, 10) == 0);
    mail_load_module(&editor);
    test_account_file();
    test_config_text();
    test_jobs();
    test_large_list();
    test_send();
    test_directory();
    editor_free(&editor);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_mail: all checks passed\n");

    return 0;
}
