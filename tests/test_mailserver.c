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
 * Test of mail (src/mail.c) with a real curl against a real server: the small
 * IMAP and POP3 server of tests/mailserver.py on 127.0.0.1 (plain text; the
 * account says "tls = none", which is only accepted for a host on this
 * computer).  mail_list and mail_fetch run through the primitives of the
 * editor, so the text arrives in a new scratch buffer named by the message,
 * and the buffer which was there is not touched.  The password goes through
 * the private file of curl and is never in a message, in a buffer or in the
 * log of the server.  Nothing uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "test_tmp.h"

#include <signal.h>
#include <sys/wait.h>

static struct editor editor;
static char log_path[PATH_MAX * 2];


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


/* Run a primitive and wait for the job.  Returns the number of buffers made. */
static size_t
run(const char *command)
{
    size_t before = bufferlist_count(&editor.buffers);

    editor.message[0] = '\0';
    editor.message_is_error = 0;
    CHECK(editor_command(&editor, command) == 0 ||
          editor.message_is_error != 0);
    net_wait(&editor.net);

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
    CHECK(run("mail_list \"imap\" \"INBOX\"") == 1);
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

    CHECK(run("mail_fetch \"imap\" \"INBOX\" 2") == 1);
    made = editor.buffers.active;
    CHECK(strcmp(made->name, "mail imap INBOX message 2") == 0);
    CHECK(text_has(made, "Subject: Second one") != 0);
    CHECK(text_has(made, "Line A\r\n.dot line\r\nLine C") != 0);
    CHECK(log_has("imap FETCH 2") != 0);

    /* No mailbox name lists the mailboxes of the account. */
    CHECK(run("mail_list \"imap\" \"\"") == 1);
    CHECK(text_has(editor.buffers.active, "INBOX") != 0);
    CHECK(text_has(editor.buffers.active, "Archive") != 0);
    CHECK(log_has("imap LIST") != 0);

    /* A message which does not exist: an error and no buffer. */
    CHECK(run("mail_fetch \"imap\" \"INBOX\" 9") == 0);
    CHECK(editor.message_is_error != 0);
}


static void
test_pop(void)
{
    struct bufent *made;

    CHECK(run("mail_list \"pop\" \"\"") == 1);
    made = editor.buffers.active;
    CHECK(strcmp(made->name, "mail pop ") == 0);
    CHECK(text_has(made, "1 ") != 0 && text_has(made, "3 ") != 0);
    CHECK(log_has("pop3 USER") != 0 && log_has("pop3 PASS") != 0);
    CHECK(log_has("pop3 LIST") != 0);

    CHECK(run("mail_fetch \"pop\" \"\" 2") == 1);
    made = editor.buffers.active;
    CHECK(text_has(made, "Subject: Second one") != 0);
    CHECK(text_has(made, "Line C") != 0);
    CHECK(log_has("pop3 RETR 2") != 0);
    CHECK(run("mail_fetch \"pop\" \"\" 7") == 0);
    CHECK(editor.message_is_error != 0);
}


static void
test_failures(void)
{
    CHECK(run("mail_list \"wrong\" \"INBOX\"") == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "s3cret") == NULL);
    CHECK(strstr(editor.message, "wrong") == NULL ||
          strstr(editor.message, "password") == NULL);
    CHECK(run("mail_fetch \"wrongpop\" \"\" 1") == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(run("mail_list \"nosuch\" \"INBOX\"") == 0);
    CHECK(strstr(editor.message, "no account file") != NULL ||
          strstr(editor.message, "There is no account file") != NULL);
    CHECK(log_has("s3cret") == 0);

    /* tls = none is refused for a host which is not on this computer. */
    {
        char path[PATH_MAX * 3];

        snprintf(path, sizeof path, "%s/cfg/mail-remote", root);
        write_file(path, "host = mail.example.com\nuser = u\npassword = p\n"
                   "tls = none\n", 0600);
        CHECK(run("mail_list \"remote\" \"INBOX\"") == 0);
        CHECK(strstr(editor.message, "tls") != NULL);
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
        execlp("python3", "python3", "-I", script, log_path, (char *) NULL);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    {
        char line[64];
        ssize_t n = read(out_pipe[0], line, sizeof line - 1);

        line[n > 0 ? n : 0] = '\0';
        CHECK(sscanf(line, "%d %d", &imap_port, &pop_port) == 2);
    }
    if (imap_port > 0 && pop_port > 0) {
        CHECK(editor_init(&editor, 80, 10) == 0);
        account("imap", "imap", imap_port, "s3cret pw");
        account("pop", "pop3", pop_port, "s3cret pw");
        account("wrong", "imap", imap_port, "not the password");
        account("wrongpop", "pop3", pop_port, "not the password");
        test_imap();
        test_pop();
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
