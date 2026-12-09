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
 * Test of the reading of a mbox file (macros/mail_mbox.cb) and of the
 * readable list and message of macros/mail_browse.cb, with files made by the
 * test: the list (number, mark of a new message, date, sender, subject), a
 * folded header, the quoting ">From " of the body, Enter in the list, the
 * errors, and the default file.  No server and no program is used.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "mail_fixture.h"
#include "test_tmp.h"

static struct editor editor;
static char mbox[PATH_MAX * 2];
static char last_text[1024];
static int last_is_error;

static const char first_mbox[] =
    "From alice@example.org Mon Jan  1 00:00:00 2026\n"
    "From: Alice <alice@example.org>\n"
    "Subject: First one\n"
    "Date: Mon, 1 Jan 2026 10:00:00 +0000\n"
    "Status: RO\n"
    "\n"
    "Hello.\n"
    ">From the old days.\n"
    "\n"
    "From carol@example.org Tue Jan  2 00:00:00 2026\n"
    "From: carol@example.org\n"
    "To: bob@example.org\n"
    "Subject: Second\n"
    " line folded\n"
    "Date: Tue, 2 Jan 2026 10:00:00 +0000\n"
    "\n"
    "Body two.\n";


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


/* Whether the text of the active buffer is the text. */
static int
text_is(const char *wanted)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);
    int same = bytes != NULL && length == strlen(wanted) &&
        memcmp(bytes, wanted, length) == 0;

    free(bytes);

    return same;
}


/* Whether the line of the active buffer (from 1) holds the text. */
static int
line_has(size_t line, const char *wanted)
{
    size_t length = 0;
    const char *text = buffer_line_text(editor.buffer, line - 1, &length);
    char copy[256];

    if (text == NULL || length >= sizeof copy) {
        return 0;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';

    return strstr(copy, wanted) != NULL;
}


/* Run a command, run the main loop, and take the last message.  Returns the
 * number of buffers which the command made. */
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


static void
test_list_and_message(void)
{
    char command[PATH_MAX * 3];

    write_file(mbox, first_mbox);
    snprintf(command, sizeof command, "mail_mbox::open_path \"%s\"", mbox);
    CHECK(run(command) == 1);
    CHECK(strstr(editor.buffers.active->name, "mail ") == editor.buffers.active
          ->name);
    CHECK(editor.buffers.active->scratch != 0);
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(buffer_modified(editor.buffer) == 0);
    CHECK(buffer_line_count(editor.buffer) == 2);
    CHECK(line_has(1, "     1   Mon, 1 Jan 2026  Alice                  "
                   "First one"));
    CHECK(line_has(2, "     2 N Tue, 2 Jan 2026  carol@example.org      "
                   "Second line folded"));
    CHECK(strstr(last_text, "2 messages") != NULL);

    /* Enter opens the message of the line. */
    CHECK(run("goto_line 1") == 0);
    macro_message_clear(editor.engine);
    editor_key(&editor, "Enter", "", 0);
    CHECK(text_is("From: Alice <alice@example.org>\n"
                  "Date: Mon, 1 Jan 2026 10:00:00 +0000\n"
                  "Subject: First one\n\nHello.\nFrom the old days.\n"));
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(buffer_modified(editor.buffer) == 0);
    CHECK(strstr(editor.buffers.active->name, "message 1") != NULL);

    /* The second message, directly, with a folded header. */
    snprintf(command, sizeof command, "mail_mbox::read_message \"%s\" 2",
             mbox);
    CHECK(run(command) == 1);
    CHECK(text_is("From: carol@example.org\nTo: bob@example.org\n"
                  "Date: Tue, 2 Jan 2026 10:00:00 +0000\n"
                  "Subject: Second line folded\n\nBody two.\n"));
}


static void
test_errors(void)
{
    char command[PATH_MAX * 3];

    snprintf(command, sizeof command, "mail_mbox::read_message \"%s\" 3",
             mbox);
    CHECK(run(command) == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "has no message 3") != NULL);
    snprintf(command, sizeof command, "mail_mbox::read_message \"%s\" 0",
             mbox);
    CHECK(run(command) == 0);
    CHECK(last_is_error != 0);
    snprintf(command, sizeof command, "mail_mbox::open_path \"%s/absent\"",
             root);
    CHECK(run(command) == 0);
    CHECK(last_is_error != 0);
    CHECK(strstr(last_text, "Cannot read") != NULL);
    snprintf(command, sizeof command, "%s/empty", root);
    write_file(command, "no message here\n");
    snprintf(command, sizeof command, "mail_mbox::open_path \"%s/empty\"",
             root);
    CHECK(run(command) == 0);
    CHECK(strstr(last_text, "has no message") != NULL);
}


static void
test_default_file(void)
{
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    setenv("MAIL", "/var/mail/someone", 1);
    CHECK(macro_execute(editor.engine, "mail_mbox::default_file", &result,
                        &error) == 0);
    CHECK(result.type == MACRO_STRING &&
          strcmp(result.s, "/var/mail/someone") == 0);
    macro_value_clear(&result);
    unsetenv("MAIL");
    setenv("USER", "pat", 1);
    CHECK(macro_execute(editor.engine, "mail_mbox::default_file", &result,
                        &error) == 0);
    CHECK(result.type == MACRO_STRING &&
          strcmp(result.s, "/var/mail/pat") == 0);
    macro_value_clear(&result);
}


int
main(void)
{
    if (tmp_make_root("mailmbox") != 0) {
        return 1;
    }
    snprintf(mbox, sizeof mbox, "%s/inbox", root);
    CHECK(editor_init(&editor, 80, 10) == 0);
    mail_load_module(&editor);
    test_list_and_message();
    test_errors();
    test_default_file();
    editor_free(&editor);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_mailmbox: all checks passed\n");

    return 0;
}
