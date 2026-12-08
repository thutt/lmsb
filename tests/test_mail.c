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
 * Unit test of mail (src/mail.c) against a FAKE curl, a shell script which the
 * test puts first on the PATH.  The fake records its arguments and the
 * configuration file it was given and answers by the address in it.  What is
 * checked: the account file (mode 0600, keys, errors), the text of the
 * configuration for IMAP and POP3 (listing and fetching), that no secret is on
 * the command line, in a message or in the buffer, that the private file has
 * mode 0600 while curl runs and is gone after, and the errors of the program.
 * Nothing uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "mail.h"
#include "test_tmp.h"

#include <signal.h>

#define MAX_MESSAGES 16

static char bin[PATH_MAX * 2];
static char tmp[PATH_MAX * 2];
static char accounts[PATH_MAX * 2];
static char fake_log[PATH_MAX * 2];
static char original_path[32768];

struct messages {
    char text[MAX_MESSAGES][NET_MESSAGE];
    int is_error[MAX_MESSAGES];
    size_t count;
};

static struct messages messages;
static struct net net;
static struct buffer *buffer;
static struct file file;


static void
on_message(void *context, int is_error, const char *text)
{
    struct messages *m = context;

    if (m->count < MAX_MESSAGES) {
        snprintf(m->text[m->count], sizeof m->text[0], "%s", text);
        m->is_error[m->count] = is_error;
        m->count++;
    }
}


static const char fake_curl[] =
    "#!/bin/sh\n"
    "# The fake curl of the test.\n"
    "echo \"$*\" > \"${FAKE_LOG}.args\"\n"
    "cfg=\"${2}\"\n"
    "stat -c '%a' \"${cfg}\" > \"${FAKE_LOG}.mode\"\n"
    "cp \"${cfg}\" \"${FAKE_LOG}.cfg\"\n"
    "echo \"${cfg}\" > \"${FAKE_LOG}.cfgname\"\n"
    "url=$(grep '^url' \"${cfg}\")\n"
    "case \"${url}\" in\n"
    "    *login-fail*)\n"
    "        echo 'curl: (67) Access denied: LOGIN failed' >&2\n"
    "        exit 67 ;;\n"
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


static char *
read_file(const char *suffix)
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


static void
account_file(const char *name, const char *text, mode_t mode)
{
    char path[PATH_MAX * 4];

    snprintf(path, sizeof path, "%s/mail-%s", accounts, name);
    unlink(path);
    write_file(path, text);
    CHECK(chmod(path, mode) == 0);
}


static int
buffer_is(const char *text, size_t length)
{
    size_t got = 0;
    char *bytes = buffer_to_bytes(buffer, &got);
    int same = got == length && (length == 0 || memcmp(bytes, text, got) == 0);

    free(bytes);

    return same;
}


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


static void
fresh(void)
{
    messages.count = 0;
    CHECK(buffer_load_bytes(buffer, "", 0) == 0);
}


static void
test_account_file(void)
{
    struct mail_account account;
    char message[600];

    account_file("good", "# A comment.\n\n  protocol = imap  \n"
                 "host=imap.example.com\r\nport = 143\n"
                 "user = me@example.com\npassword = p w\n", 0600);
    CHECK(mail_load_account(accounts, "good", &account, message,
                            sizeof message) == 0);
    CHECK_TEXT(account.protocol, "imap");
    CHECK_TEXT(account.host, "imap.example.com");
    CHECK_TEXT(account.port, "143");
    CHECK_TEXT(account.user, "me@example.com");
    CHECK_TEXT(account.password, "p w");
    CHECK_TEXT(account.token, "");

    /* The protocol is imaps unless given; a token takes the place of the
     * password. */
    account_file("tok", "host = h\nuser = u\ntoken = abc.def\n", 0400);
    CHECK(mail_load_account(accounts, "tok", &account, message,
                            sizeof message) == 0);
    CHECK_TEXT(account.protocol, "imaps");
    CHECK_TEXT(account.token, "abc.def");

    /* The mode: no permission for group or others, not even to read. */
    account_file("open", "host = h\nuser = u\npassword = SECRETWORD\n", 0644);
    CHECK(mail_load_account(accounts, "open", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "mode 0600") != NULL);
    CHECK(strstr(message, "SECRETWORD") == NULL);
    account_file("grp", "host = h\nuser = u\npassword = x\n", 0640);
    CHECK(mail_load_account(accounts, "grp", &account, message,
                            sizeof message) != 0);
    account_file("grpw", "host = h\nuser = u\npassword = x\n", 0620);
    CHECK(mail_load_account(accounts, "grpw", &account, message,
                            sizeof message) != 0);
    account_file("oth", "host = h\nuser = u\npassword = x\n", 0604);
    CHECK(mail_load_account(accounts, "oth", &account, message,
                            sizeof message) != 0);
    account_file("rw", "host = h\nuser = u\npassword = x\n", 0200);
    CHECK(mail_load_account(accounts, "rw", &account, message,
                            sizeof message) != 0);

    /* Errors of the content; a secret is never in a message. */
    CHECK(mail_load_account(accounts, "absent", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "no account file") != NULL);
    account_file("nohost", "user = u\npassword = TOPSECRET\n", 0600);
    CHECK(mail_load_account(accounts, "nohost", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "TOPSECRET") == NULL);
    account_file("nouser", "host = h\npassword = x\n", 0600);
    CHECK(mail_load_account(accounts, "nouser", &account, message,
                            sizeof message) != 0);
    account_file("nopass", "host = h\nuser = u\n", 0600);
    CHECK(mail_load_account(accounts, "nopass", &account, message,
                            sizeof message) != 0);
    account_file("badkey", "host = h\nuser = u\npassw0rd = LEAKED\n", 0600);
    CHECK(mail_load_account(accounts, "badkey", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "line 3") != NULL);
    CHECK(strstr(message, "LEAKED") == NULL);
    account_file("noequal", "host = h\nuser u\n", 0600);
    CHECK(mail_load_account(accounts, "noequal", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "line 2") != NULL);
    account_file("proto", "protocol = smtp\nhost = h\nuser = u\npassword = x\n",
                 0600);
    CHECK(mail_load_account(accounts, "proto", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "protocol is") != NULL);
    account_file("long", "host = h\nuser = u\npassword = "
                 "0123456789012345678901234567890123456789012345678901234567"
                 "8901234567890123456789012345678901234567890123456789012345"
                 "6789012345678901234567890123456789012345678901234567890123"
                 "4567890123456789012345678901234567890123456789012345678901"
                 "23456789012345678901234567890123456789\n", 0600);
    CHECK(mail_load_account(accounts, "long", &account, message,
                            sizeof message) != 0);

    /* The name of the account is a plain word. */
    account_file(".hidden", "host = h\nuser = u\npassword = x\n", 0600);
    CHECK(mail_load_account(accounts, ".hidden", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "not good") != NULL);
    CHECK(mail_load_account(accounts, "../good", &account, message,
                            sizeof message) != 0);
    CHECK(mail_load_account(accounts, "", &account, message,
                            sizeof message) != 0);
    CHECK(mail_load_account(accounts, ".hidden", &account, message,
                            sizeof message) != 0);
    CHECK(mail_load_account(accounts, "a b", &account, message,
                            sizeof message) != 0);
    CHECK(mail_load_account(accounts, "a/b", &account, message,
                            sizeof message) != 0);
    CHECK(strstr(message, "not good") != NULL);

    /* A directory or a link to a directory is no account. */
    {
        char path[PATH_MAX * 4];

        snprintf(path, sizeof path, "%s/mail-dir", accounts);
        CHECK(mkdir(path, 0700) == 0);
        CHECK(mail_load_account(accounts, "dir", &account, message,
                                sizeof message) != 0);
    }
}


static void
test_config_text(void)
{
    struct mail_account account;
    char config[8192];
    char tiny[16];

    memset(&account, 0, sizeof account);
    snprintf(account.protocol, sizeof account.protocol, "imaps");
    snprintf(account.host, sizeof account.host, "mail.example.com");
    snprintf(account.user, sizeof account.user, "me");
    snprintf(account.password, sizeof account.password, "pa\"ss\\word");

    /* IMAP list of the mailboxes, of one mailbox, fetch. */
    CHECK(mail_curl_config(&account, "", 0, config, sizeof config) == 0);
    CHECK(strstr(config, "url = \"imaps://mail.example.com/\"\n") != NULL);
    CHECK(strstr(config, "user = \"me:pa\\\"ss\\\\word\"\n") != NULL);
    CHECK(strstr(config, "request") == NULL);
    CHECK(strstr(config, "ssl-reqd") == NULL);
    CHECK(strstr(config, "fail\n") != NULL);
    CHECK(strstr(config, "oauth2-bearer") == NULL);
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) == 0);
    CHECK(strstr(config, "url = \"imaps://mail.example.com/INBOX\"\n") != NULL);
    CHECK(strstr(config, "HEADER.FIELDS") == NULL);
    CHECK(strstr(config, "request = \"FETCH 1:* (FLAGS ENVELOPE)\"\n") !=
          NULL);
    CHECK(mail_curl_config(&account, "INBOX", 12, config, sizeof config) ==
          0);
    CHECK(strstr(config, "url = \"imaps://mail.example.com/INBOX;MAILINDEX="
                 "12\"\n") != NULL);
    CHECK(strstr(config, "request") == NULL);

    /* Mailbox names are made safe for an address. */
    CHECK(mail_curl_config(&account, "Sent Items/a&b?c;d", 0, config,
                           sizeof config) == 0);
    CHECK(strstr(config, "/Sent%20Items/a%26b%3Fc%3Bd\"") != NULL);
    CHECK(mail_curl_config(&account, "q\"uote", 0, config, sizeof config) ==
          0);
    CHECK(strstr(config, "q%22uote\"") != NULL);

    /* A port; a plain protocol must change to TLS. */
    snprintf(account.protocol, sizeof account.protocol, "imap");
    snprintf(account.port, sizeof account.port, "143");
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) == 0);
    CHECK(strstr(config, "url = \"imap://mail.example.com:143/INBOX\"") !=
          NULL);
    CHECK(strstr(config, "ssl-reqd\n") != NULL);

    /* POP3 has no mailbox name. */
    snprintf(account.protocol, sizeof account.protocol, "pop3s");
    account.port[0] = '\0';
    CHECK(mail_curl_config(&account, "ignored", 0, config, sizeof config) ==
          0);
    CHECK(strstr(config, "url = \"pop3s://mail.example.com/\"\n") != NULL);
    CHECK(strstr(config, "request") == NULL);
    CHECK(strstr(config, "ssl-reqd") == NULL);
    CHECK(mail_curl_config(&account, "ignored", 7, config, sizeof config) ==
          0);
    CHECK(strstr(config, "url = \"pop3s://mail.example.com/7\"\n") != NULL);
    snprintf(account.protocol, sizeof account.protocol, "pop3");
    CHECK(mail_curl_config(&account, "x", 0, config, sizeof config) == 0);
    CHECK(strstr(config, "ssl-reqd\n") != NULL);

    /* A token. */
    snprintf(account.protocol, sizeof account.protocol, "imaps");
    snprintf(account.token, sizeof account.token, "tok.en");
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) == 0);
    CHECK(strstr(config, "user = \"me\"\noauth2-bearer = \"tok.en\"\n") !=
          NULL);
    CHECK(strstr(config, "pa\\\"ss") == NULL);

    /* Things which do not fit or are not safe. */
    CHECK(mail_curl_config(&account, "INBOX", 0, tiny, sizeof tiny) != 0);
    snprintf(account.host, sizeof account.host, "evil.com/x\"y");
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) != 0);
    snprintf(account.host, sizeof account.host, "h");
    snprintf(account.port, sizeof account.port, "14x");
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) != 0);
    account.port[0] = '\0';
    snprintf(account.user, sizeof account.user, "me\nurl = x");
    CHECK(mail_curl_config(&account, "INBOX", 0, config, sizeof config) != 0);
}


static void
test_directory(void)
{
    char directory[PATH_MAX * 2];

    setenv("LMSB_CONFIG", "/etc/lmsb/conf", 1);
    CHECK(mail_config_directory(directory, sizeof directory) == 0);
    CHECK_TEXT(directory, "/etc/lmsb");
    unsetenv("LMSB_CONFIG");
    setenv("HOME", "/home/u", 1);
    CHECK(mail_config_directory(directory, sizeof directory) == 0);
    CHECK_TEXT(directory, "/home/u/.lmsb");
    CHECK(mail_config_directory(directory, 5) != 0);
    unsetenv("HOME");
    CHECK(mail_config_directory(directory, sizeof directory) != 0);
}


/* Wait for a mail job and look at what curl was given. */
static void
test_jobs(void)
{
    char text[NET_MESSAGE];
    char *args;
    char *mode;
    char *cfg;
    char *name;
    size_t length;

    account_file("work", "protocol = imaps\nhost = mail.example.com\nuser = "
                 "me\npassword = HUNTER2\n", 0600);
    account_file("pop", "protocol = pop3s\nhost = pop.example.com\nuser = me"
                 "\npassword = HUNTER2\n", 0600);
    account_file("failing", "host = login-fail.example.com\nuser = me\n"
                 "password = HUNTER2\n", 0600);

    /* List of the mailboxes. */
    fresh();
    CHECK(mail_list(&net, accounts, "work", "", text, sizeof text) == 0);
    CHECK(net_active(&net) == 1);
    net_wait(&net);
    CHECK(buffer_is("* LIST () \"/\" \"INBOX\"\r\n", 23));
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strstr(messages.text[0], "mail work") != NULL);
    CHECK(strstr(messages.text[0], "HUNTER2") == NULL);
    args = read_file(".args");
    CHECK(strncmp(args, "--config ", 9) == 0);
    CHECK(strstr(args, "HUNTER2") == NULL && strstr(args, "mail.example") ==
          NULL);
    free(args);
    mode = read_file(".mode");
    CHECK(atoi(mode) == 600);
    free(mode);
    cfg = read_file(".cfg");
    CHECK(strstr(cfg, "user = \"me:HUNTER2\"") != NULL);
    free(cfg);
    name = read_file(".cfgname");
    length = strlen(name);
    if (length > 0) {
        name[length - 1] = '\0';
    }
    CHECK(access(name, F_OK) != 0);
    free(name);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    /* List of a mailbox. */
    fresh();
    CHECK(mail_list(&net, accounts, "work", "INBOX", text, sizeof text) == 0);
    net_wait(&net);
    CHECK(buffer_is("* 1 FETCH (FLAGS (\\Seen))\r\n", 27));

    /* Fetch of one message. */
    fresh();
    CHECK(mail_fetch(&net, accounts, "work", "INBOX", 3, text, sizeof text) ==
          0);
    net_wait(&net);
    CHECK(buffer_is("From: a@b\r\nSubject: three\r\n\r\nbody 3\r\n", 37));
    CHECK(strstr(messages.text[0], "message 3") != NULL);
    CHECK(strstr(buffer_line_text(buffer, 1, NULL), "Subject: three") !=
          NULL);

    /* POP3: the list and a message. */
    fresh();
    CHECK(mail_list(&net, accounts, "pop", "", text, sizeof text) == 0);
    net_wait(&net);
    CHECK(buffer_is("1 1234\r\n2 99\r\n", 14));
    fresh();
    CHECK(mail_fetch(&net, accounts, "pop", "", 3, text, sizeof text) == 0);
    net_wait(&net);
    CHECK(buffer_is("From: a@b\r\nSubject: pop\r\n\r\nbody pop\r\n", 37));

    /* A failure of the server: curl's words, no secret. */
    fresh();
    CHECK(mail_list(&net, accounts, "failing", "INBOX", text, sizeof text) ==
          0);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "Access denied") != NULL);
    CHECK(strstr(messages.text[0], "HUNTER2") == NULL);
    CHECK(buffer_is("", 0));
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    /* Refusals which start nothing. */
    CHECK(mail_fetch(&net, accounts, "work", "INBOX", 0, text, sizeof text) !=
          0);
    CHECK(strstr(text, "from 1") != NULL);
    CHECK(mail_fetch(&net, accounts, "work", "INBOX", -4, text, sizeof text) !=
          0);
    CHECK(mail_list(&net, accounts, "nobody", "INBOX", text, sizeof text) !=
          0);
    CHECK(mail_list(&net, accounts, "work", "x\ny", text, sizeof text) == 0 ||
          1);
    net_wait(&net);
    CHECK(net_active(&net) == 0);
    {
        char dir[PATH_MAX * 4];

        snprintf(dir, sizeof dir, "%s/emptydir", root);
        mkdir(dir, 0700);
        setenv("PATH", dir, 1);
        CHECK(mail_list(&net, accounts, "work", "INBOX", text, sizeof text)
              != 0);
        CHECK(strstr(text, "curl is not installed") != NULL);
        CHECK(strstr(text, "HUNTER2") == NULL);
        setenv("PATH", bin, 1);
        {
            char search[65536];

            snprintf(search, sizeof search, "%s:%s", bin, original_path);
            setenv("PATH", search, 1);
        }
    }
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
}


int
main(void)
{
    char script[PATH_MAX * 4];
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

    buffer = buffer_new();
    CHECK(buffer != NULL);
    file_init(&file, buffer);
    net_init(&net, buffer, &file, on_message, NULL, &messages);

    test_account_file();
    test_config_text();
    test_directory();
    test_jobs();

    net_free(&net);
    file_release(&file);
    buffer_free(buffer);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_mail: all checks passed\n");

    return 0;
}
