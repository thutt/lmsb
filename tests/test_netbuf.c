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
 * Unit test of the buffers of network text (src/netbuf.c and the hooks of
 * src/remote.c): with the table of buffers, a remote file gets a buffer of its
 * own when edit_file starts the read.  A fake ssh (a shell script first on
 * the PATH) runs the remote script on this computer.  Nothing uses the clock.
 * The scratch buffer of a URL is tested by test_url.c.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "test_tmp.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

static struct editor editor;
static char data[PATH_MAX * 2];

static const char fake_ssh[] =
    "#!/bin/sh\n"
    "while [ ${#} -gt 0 ]; do\n"
    "    case \"${1}\" in\n"
    "        -o) shift 2 ;;\n"
    "        -T) shift ;;\n"
    "        --) shift; break ;;\n"
    "        *) break ;;\n"
    "    esac\n"
    "done\n"
    "host=\"${1}\"\n"
    "shift\n"
    "if [ \"${host}\" = down.example ]; then\n"
    "    echo 'ssh: Could not resolve hostname down.example' >&2\n"
    "    exit 255\n"
    "fi\n"
    "exec sh -c \"${*}\"\n";


static void
write_file(const char *path, const char *bytes, size_t length)
{
    FILE *stream = fopen(path, "wb");

    CHECK(stream != NULL);
    if (stream != NULL) {
        CHECK(fwrite(bytes, 1, length, stream) == length);
        fclose(stream);
    }
}


static int
text_is(const struct bufent *entry, const char *text)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(entry->buffer, &length);
    int same = bytes != NULL && length == strlen(text) &&
        memcmp(bytes, text, length) == 0;

    free(bytes);

    return same;
}


static void
command(const char *text)
{
    CHECK(editor_command(&editor, text) == 0);
}


static void
test_remote(void)
{
    char name[PATH_MAX * 4];
    char line[PATH_MAX * 5];
    char path[PATH_MAX * 3];
    struct bufent *old = editor.buffers.active;
    struct bufent *made;
    size_t before = bufferlist_count(&editor.buffers);
    FILE *stream;
    char bytes[64];
    size_t got;

    snprintf(path, sizeof path, "%s/a.txt", data);
    write_file(path, "remote text\nsecond\n", 19);
    CHECK(buffer_insert(old->buffer, 0, 0, "kept", 4) == 0);
    snprintf(name, sizeof name, "/ssh:h:%s", path);
    snprintf(line, sizeof line, "edit_file \"%s\"", name);

    /* The buffer exists at once, empty, and the window shows it; the other
     * buffer is not asked about and not touched. */
    command(line);
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    made = editor.buffers.active;
    CHECK(made != old);
    CHECK(strcmp(made->name, "a.txt") == 0);
    CHECK(text_is(made, ""));
    CHECK(text_is(old, "kept"));
    CHECK(buffer_modified(old->buffer) != 0);
    CHECK(net_active(&editor.net) == 1);
    net_wait(&editor.net);
    CHECK(text_is(made, "remote text\nsecond\n"));
    CHECK(buffer_modified(made->buffer) == 0);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, name) == 0);
    CHECK(strstr(editor.message, "Read 19 bytes") != NULL);
    CHECK(editor.view.line == 0);

    /* Opened again, the buffer is shown and nothing is read. */
    command("next_buffer");
    CHECK(editor.buffers.active != made);
    command(line);
    CHECK(editor.buffers.active == made);
    CHECK(net_active(&editor.net) == 0);
    CHECK(bufferlist_count(&editor.buffers) == before + 1);

    /* The text arrives when another buffer is current: it goes to its own. */
    command("delete_buffer 0");
    snprintf(path, sizeof path, "%s/b.txt", data);
    write_file(path, "bee\n", 4);
    snprintf(name, sizeof name, "/ssh:h:%s", path);
    snprintf(line, sizeof line, "edit_file \"%s\"", name);
    command(line);
    made = editor.buffers.active;
    command("next_buffer");
    CHECK(editor.buffers.active != made);
    net_wait(&editor.net);
    CHECK(text_is(made, "bee\n"));
    CHECK(text_is(editor.buffers.active, text_is(old, "kept") != 0 ?
                  "kept" : ""));

    /* A save of a buffer which is not current writes that buffer. */
    CHECK(buffer_insert(made->buffer, 0, 0, "X", 1) == 0);
    CHECK(file_save(bufferlist_file(&editor.buffers, made), 0, bytes,
                    sizeof bytes) == FILES_PENDING);
    net_wait(&editor.net);
    stream = fopen(path, "r");
    CHECK(stream != NULL);
    got = stream != NULL ? fread(bytes, 1, sizeof bytes - 1, stream) : 0;
    bytes[got] = '\0';
    if (stream != NULL) {
        fclose(stream);
    }
    CHECK_TEXT(bytes, "Xbee\n");
    CHECK(buffer_modified(made->buffer) == 0);

    /* A host which cannot be reached leaves an empty buffer with the
     * message. */
    before = bufferlist_count(&editor.buffers);
    command("edit_file \"/ssh:down.example:/x\"");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    made = editor.buffers.active;
    net_wait(&editor.net);
    CHECK(text_is(made, ""));
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "Could not resolve") != NULL);

    /* A buffer which is closed while the text is on its way gets nothing. */
    snprintf(path, sizeof path, "%s/c.txt", data);
    write_file(path, "see\n", 4);
    snprintf(line, sizeof line, "edit_file \"/ssh:h:%s\"", path);
    command(line);
    CHECK(net_active(&editor.net) == 1);
    made = editor.buffers.active;
    CHECK(windows_delete_buffer(&editor.windows, made) != NULL);
    net_wait(&editor.net);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "was closed") != NULL);
}


int
main(void)
{
    char bin[PATH_MAX * 2];
    char script[PATH_MAX * 3];
    char path[98304];
    const char *old = getenv("PATH");

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("netbuf") != 0) {
        return 1;
    }
    snprintf(bin, sizeof bin, "%s/bin", root);
    snprintf(data, sizeof data, "%s/data", root);
    CHECK(mkdir(bin, 0700) == 0);
    CHECK(mkdir(data, 0700) == 0);
    snprintf(script, sizeof script, "%s/ssh", bin);
    write_file(script, fake_ssh, sizeof fake_ssh - 1);
    CHECK(chmod(script, 0700) == 0);
    snprintf(path, sizeof path, "%s:%s", bin, old != NULL ? old : "/usr/bin");
    setenv("PATH", path, 1);
    setenv("TMPDIR", root, 1);
    CHECK(editor_init(&editor, 80, 10) == 0);
    command("create_buffer \"spare\" \"\" 0");

    test_remote();
    editor_free(&editor);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_netbuf: all checks passed\n");

    return 0;
}
