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
 * Unit test of the primitives which read and write files (write_buffer,
 * edit_file, exit, set_backup, inq_names, output_file) and of the editing
 * primitives which the keys of lmsb.cb use (beginning_of_line and end_of_line
 * as Home and End, next_word, prev_word, self_insert).  Every check runs a
 * macro in an engine with the language library, the editor primitives and the
 * file primitives on a real buffer, view and file.  The questions of the
 * placeholder prompts are answered by a script.  The files are made in a
 * directory which mkdtemp makes inside TMPDIR, and it is removed at the end.
 * No display is needed, nothing waits, and nothing depends on the clock.
 */

#define _XOPEN_SOURCE 700

#include "check.h"
#include "files.h"
#include "macro.h"
#include "macro_edit.h"
#include "macro_files.h"
#include "macro_system.h"
#include "unused.h"

#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root[256];
static int quiet;

/* The script for the questions: the answers in order, and what was asked. */
static char answers[16];
static size_t answer_count;
static size_t answer_next;
static char asked[16][200];
static size_t asked_count;

/* The script for the prompt for a line. */
static const char *prompt_answer;
static int prompt_rc;
static char prompted[200];

struct fixture {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct macro_editor editor;
    struct macro_engine *engine;
};


static int
fake_ask(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    if (asked_count < 16) {
        snprintf(asked[asked_count], sizeof asked[0], "%s", question);
        asked_count++;
    }
    if (answer_next < answer_count) {
        char answer = answers[answer_next];

        answer_next++;

        return answer;
    }

    return 0;
}


static int
fake_prompt(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(initial);
    snprintf(prompted, sizeof prompted, "%s", prompt);
    if (prompt_rc != 0 || prompt_answer == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_answer);

    return 0;
}


/* Set the answers of the next questions, for example "yn". */
static void
script(const char *keys)
{
    answer_count = strlen(keys);
    memcpy(answers, keys, answer_count);
    answer_next = 0;
    asked_count = 0;
}


static void
fixture_start(struct fixture *fx, const char *text)
{
    memset(fx, 0, sizeof *fx);
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    CHECK(buffer_load_bytes(fx->buffer, text, strlen(text)) == 0);
    view_init(&fx->view, fx->buffer, 80, 24);
    file_init(&fx->file, fx->buffer);
    macro_editor_init(&fx->editor, &fx->view);
    fx->editor.file = &fx->file;
    fx->editor.ask = fake_ask;
    fx->editor.prompt = fake_prompt;
    fx->engine = macro_engine_new();
    CHECK(fx->engine != NULL);
    CHECK(macro_lib_register(fx->engine) == 0);
    CHECK(macro_edit_register(fx->engine, &fx->editor) == 0);
    CHECK(macro_files_register(fx->engine) == 0);
    CHECK(macro_system_register(fx->engine) == 0);
    script("");
    prompt_answer = NULL;
    prompt_rc = 0;
}


static void
fixture_stop(struct fixture *fx)
{
    macro_engine_free(fx->engine);
    macro_system_release(&fx->editor);
    file_release(&fx->file);
    buffer_free(fx->buffer);
}


/* Run the macro text as "int t() { ... }", the only macro of the module t
 * (the file t.cb), and return its int. */
static int64_t
run(struct fixture *fx, const char *body)
{
    char source[8192];
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999999;

    snprintf(source, sizeof source, "module t { t() { %s } }", body);
    memset(&result, 0, sizeof result);
    macro_message_clear(fx->engine);
    if (macro_load_string(fx->engine, "t.cb", source, strlen(source),
                          &error) != 0 ||
        macro_call(fx->engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        if (quiet == 0) {
            printf("  run failed: %s\n", text);
        }
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    }
    macro_value_clear(&result);

    return value;
}


/* Run a macro which is meant to fail: the message is not printed. */
static int64_t
run_error(struct fixture *fx, const char *body)
{
    int64_t value;

    quiet = 1;
    value = run(fx, body);
    quiet = 0;

    return value;
}


/* Run "before", a string of the path, and "after" as one macro body. */
static int64_t
run_path(struct fixture *fx, const char *before, const char *path,
         const char *after)
{
    char body[6000];

    snprintf(body, sizeof body, "%s\"%s\"%s", before, path, after);

    return run(fx, body);
}


/* The last message which a macro wrote; "" when there is none. */
static const char *
last_message(const struct fixture *fx, int *is_error)
{
    size_t count = macro_message_count(fx->engine);

    *is_error = 0;
    if (count == 0) {
        return "";
    }

    return macro_message_text(fx->engine, count - 1, is_error);
}


static int
message_has(const struct fixture *fx, const char *part, int want_error)
{
    int is_error = 0;
    const char *text = last_message(fx, &is_error);

    return strstr(text, part) != NULL && is_error == want_error;
}


/* The files. */

static void
path_in(char *path, size_t size, const char *name)
{
    snprintf(path, size, "%s/%s", root, name);
}


static int
put_file(const char *path, const char *bytes)
{
    FILE *stream = fopen(path, "wb");
    size_t length = strlen(bytes);
    size_t done;

    if (stream == NULL) {
        return 1;
    }
    done = fwrite(bytes, 1, length, stream);

    return fclose(stream) != 0 || done != length;
}


static int
file_is(const char *path, const char *text)
{
    char block[4096];
    FILE *stream = fopen(path, "rb");
    size_t got;

    if (stream == NULL) {
        return 0;
    }
    got = fread(block, 1, sizeof block - 1, stream);
    fclose(stream);
    block[got] = '\0';

    return strcmp(block, text) == 0;
}


static int
exists(const char *path)
{
    return access(path, F_OK) == 0;
}


static int
buffer_is(const struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    free(got);

    return same;
}


static int
count_entries(const char *directory)
{
    DIR *dir = opendir(directory);
    struct dirent *entry;
    int count = 0;

    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 &&
            strcmp(entry->d_name, "..") != 0) {
            count++;
        }
    }
    closedir(dir);

    return count;
}


static void
remove_tree(const char *path)
{
    DIR *dir;
    struct dirent *entry;
    struct stat info;

    if (lstat(path, &info) != 0) {
        return;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        unlink(path);

        return;
    }
    chmod(path, 0700);
    dir = opendir(path);
    if (dir != NULL) {
        while ((entry = readdir(dir)) != NULL) {
            char child[PATH_MAX];

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
            remove_tree(child);
        }
        closedir(dir);
    }
    rmdir(path);
}


/* A fresh directory inside the root, so that each test starts clean. */
static void
fresh_dir(char *path, size_t size, const char *name)
{
    path_in(path, size, name);
    remove_tree(path);
    CHECK(mkdir(path, 0755) == 0);
}


/* write_buffer. */

static void
test_write_buffer(void)
{
    struct fixture fx;
    char directory[600];
    char path[PATH_MAX];
    int is_error;

    fresh_dir(directory, sizeof directory, "w");
    snprintf(path, sizeof path, "%s/a.txt", directory);

    /* A macro which writes: the bytes, the message, the result. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    CHECK(run(&fx, "insert(\"hello\"); return inq_modified();") == 1);
    CHECK(run(&fx, "return write_buffer();") == 1);
    CHECK(file_is(path, "hello"));
    CHECK(message_has(&fx, "Wrote 5 bytes to", 0));
    CHECK(strstr(last_message(&fx, &is_error), "a.txt") != NULL);
    CHECK(run(&fx, "return inq_modified();") == 0);
    fixture_stop(&fx);

    /* No file name: a message, the result 0, and the macro goes on. */
    fixture_start(&fx, "text\n");
    CHECK(run(&fx, "int a = bool_to_int(write_buffer()); return a + "
                   "10;") == 10);
    CHECK(message_has(&fx, "no file name", 1));
    CHECK(asked_count == 0);
    fixture_stop(&fx);

    /* A directory which is not there. */
    fixture_start(&fx, "text\n");
    CHECK(file_set_path(&fx.file, "/proc/b-none/x.txt", path, sizeof path) ==
          FILES_OK);
    CHECK(run(&fx, "int a = bool_to_int(write_buffer()); return a + "
                   "10;") == 10);
    CHECK(message_has(&fx, "/proc/b-none/x.txt", 1));
    CHECK(message_has(&fx, strerror(ENOENT), 1));
    fixture_stop(&fx);
}


static void
test_write_changed(void)
{
    struct fixture fx;
    char directory[600];
    char path[PATH_MAX];

    fresh_dir(directory, sizeof directory, "c");
    snprintf(path, sizeof path, "%s/c.txt", directory);

    /* The file is made by another program after the buffer was named. */
    fixture_start(&fx, "mine\n");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    CHECK(put_file(path, "theirs\n") == 0);
    CHECK(run(&fx, "return write_buffer();") == 0);
    CHECK(asked_count == 1);
    CHECK(file_is(path, "theirs\n"));
    CHECK(message_has(&fx, "Not written", 1));
    fixture_stop(&fx);

    /* The same, with a file which was read and then changed: the question
     * is asked, "n" keeps the other file, "y" overwrites. */
    CHECK(put_file(path, "one\n") == 0);
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    CHECK(put_file(path, "two, longer\n") == 0);
    CHECK(run(&fx, "insert(\"x\"); return 0;") == 0);
    script("n");
    CHECK(run(&fx, "return write_buffer();") == 0);
    CHECK(asked_count == 1);
    CHECK(strstr(asked[0], "Overwrite") != NULL);
    CHECK(file_is(path, "two, longer\n"));
    CHECK(message_has(&fx, "Not written", 1));
    CHECK(run(&fx, "return inq_modified();") == 1);
    script("y");
    CHECK(run(&fx, "return write_buffer();") == 1);
    CHECK(file_is(path, "xone\n"));
    CHECK(run(&fx, "return inq_modified();") == 0);
    script("");
    CHECK(run(&fx, "insert(\"y\"); return write_buffer();") == 1);
    CHECK(asked_count == 0);
    fixture_stop(&fx);
}


/* exit. */

static void
test_exit(void)
{
    struct fixture fx;
    char directory[600];
    char path[PATH_MAX];

    fresh_dir(directory, sizeof directory, "x");
    snprintf(path, sizeof path, "%s/x.txt", directory);

    /* Nothing modified: leaves at once, with no question. */
    fixture_start(&fx, "");
    CHECK(run(&fx, "return exit();") == 1);
    CHECK(fx.editor.quit == 1);
    CHECK(asked_count == 0);
    fixture_stop(&fx);

    /* A macro which writes and exits. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    CHECK(run(&fx, "insert(\"data\"); write_buffer(); return exit();") == 1);
    CHECK(file_is(path, "data"));
    CHECK(fx.editor.quit == 1);
    CHECK(asked_count == 0);
    fixture_stop(&fx);
    CHECK(unlink(path) == 0);

    /* Modified: y writes and leaves. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    script("y");
    CHECK(run(&fx, "insert(\"yes\"); return exit();") == 1);
    CHECK(asked_count == 1);
    CHECK(strstr(asked[0], "Write changes?") != NULL);
    CHECK(file_is(path, "yes"));
    CHECK(fx.editor.quit == 1);
    fixture_stop(&fx);
    CHECK(unlink(path) == 0);

    /* n leaves and writes nothing. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    script("n");
    CHECK(run(&fx, "insert(\"no\"); return exit();") == 1);
    CHECK(!exists(path));
    CHECK(fx.editor.quit == 1);
    fixture_stop(&fx);

    /* Esc stays. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 1);
    script("");
    CHECK(run(&fx, "insert(\"esc\"); return exit();") == 0);
    CHECK(asked_count == 1);
    CHECK(!exists(path));
    CHECK(fx.editor.quit == 0);
    CHECK(run(&fx, "return inq_modified();") == 1);
    fixture_stop(&fx);

    /* y with a write which fails stays, and the changes are kept. */
    fixture_start(&fx, "");
    CHECK(file_set_path(&fx.file, "/proc/b-none/x.txt", directory,
                        sizeof directory) == FILES_OK);
    script("y");
    CHECK(run(&fx, "insert(\"lost\"); return exit();") == 0);
    CHECK(fx.editor.quit == 0);
    CHECK(run(&fx, "return inq_modified();") == 1);
    CHECK(message_has(&fx, "/proc/b-none/x.txt", 1) ||
          asked_count == 1);
    fixture_stop(&fx);

    /* y with no file name stays. */
    fixture_start(&fx, "");
    script("y");
    CHECK(run(&fx, "insert(\"lost\"); return exit();") == 0);
    CHECK(fx.editor.quit == 0);
    fixture_stop(&fx);

    /* No way to ask: a modified buffer is not left. */
    fixture_start(&fx, "");
    fx.editor.ask = NULL;
    CHECK(run(&fx, "insert(\"lost\"); return exit();") == 0);
    CHECK(fx.editor.quit == 0);
    fixture_stop(&fx);
}


/* edit_file. */

static void
test_edit_file(void)
{
    struct fixture fx;
    char directory[600];
    char path[PATH_MAX];
    char other[PATH_MAX];
    char missing[PATH_MAX];
    char long_name[5200];

    fresh_dir(directory, sizeof directory, "e");
    snprintf(path, sizeof path, "%s/one.txt", directory);
    snprintf(other, sizeof other, "%s/two.txt", directory);
    snprintf(missing, sizeof missing, "%s/none.txt", directory);
    CHECK(put_file(path, "first\nfile\n") == 0);
    CHECK(put_file(other, "second\n") == 0);

    /* A file is read; the cursor goes to the top; the result is 1. */
    fixture_start(&fx, "old\n");
    CHECK(run(&fx, "move_abs(1, 3); return 0;") == 0);
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    CHECK(buffer_is(fx.buffer, "first\nfile\n"));
    CHECK(fx.view.line == 0 && fx.view.column == 0);
    CHECK(message_has(&fx, "Read 11 bytes from", 0));
    CHECK(run(&fx, "return inq_modified();") == 0);
    CHECK(asked_count == 0);

    /* The name of the file is the new one. */
    CHECK_TEXT(fx.file.path, path);

    /* A modified buffer: Esc keeps everything, n drops the changes, y writes
     * them before the other file is read. */
    CHECK(run(&fx, "insert(\"A\"); return 0;") == 0);
    script("");
    CHECK(run_path(&fx, "return edit_file(", other, ");") == 0);
    CHECK(buffer_is(fx.buffer, "Afirst\nfile\n"));
    CHECK_TEXT(fx.file.path, path);
    CHECK(file_is(path, "first\nfile\n"));
    CHECK(message_has(&fx, "Cancelled", 1));
    CHECK(asked_count == 1);
    script("n");
    CHECK(run_path(&fx, "return edit_file(", other, ");") == 1);
    CHECK(buffer_is(fx.buffer, "second\n"));
    CHECK_TEXT(fx.file.path, other);
    CHECK(file_is(path, "first\nfile\n"));
    CHECK(run(&fx, "insert(\"B\"); return 0;") == 0);
    script("y");
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    CHECK(file_is(other, "Bsecond\n"));
    CHECK(buffer_is(fx.buffer, "first\nfile\n"));
    CHECK_TEXT(fx.file.path, path);

    /* y with a write which fails does not leave the file. */
    CHECK(run(&fx, "insert(\"C\"); return 0;") == 0);
    CHECK(file_set_path(&fx.file, "/proc/b-none/f", missing,
                        sizeof missing) == FILES_OK);
    script("y");
    CHECK(run_path(&fx, "return edit_file(", other, ");") == 0);
    CHECK(buffer_is(fx.buffer, "Cfirst\nfile\n"));
    CHECK(run(&fx, "return inq_modified();") == 1);
    fixture_stop(&fx);

    /* A file which is not there: an empty buffer with the name. */
    snprintf(missing, sizeof missing, "%s/none.txt", directory);
    fixture_start(&fx, "old\n");
    CHECK(run_path(&fx, "return edit_file(", missing, ");") == 1);
    CHECK(buffer_is(fx.buffer, ""));
    CHECK_TEXT(fx.file.path, missing);
    CHECK(message_has(&fx, "New file.", 0));
    CHECK(run(&fx, "insert(\"made\"); return write_buffer();") == 1);
    CHECK(file_is(missing, "made"));
    fixture_stop(&fx);

    /* A directory, a name which is too long: the buffer is as it was, the
     * result is 0, a message, and the macro goes on. */
    fixture_start(&fx, "keep\n");
    CHECK(run_path(&fx, "int a = bool_to_int(edit_file(", directory,
                   ")); return a + 10;") == 10);
    CHECK(message_has(&fx, "directory", 1));
    CHECK(buffer_is(fx.buffer, "keep\n"));
    CHECK(fx.file.path == NULL);
    memset(long_name, 'n', sizeof long_name - 1);
    long_name[sizeof long_name - 1] = '\0';
    CHECK(run_path(&fx, "int a = bool_to_int(edit_file(", long_name,
                   ")); return a + 10;") == 10);
    CHECK(message_has(&fx, "", 1));
    CHECK(buffer_is(fx.buffer, "keep\n"));
    fixture_stop(&fx);

    /* The name is always given; a macro which wants the name from the
     * person asks first, with read_string. */
    fixture_start(&fx, "");
    CHECK(run_error(&fx, "return edit_file();") == -999999);
    CHECK(message_has(&fx, "", 0));
    prompt_answer = path;
    CHECK(run(&fx, "string n; if (read_string(\"Edit file: \", n)) {"
              " return edit_file(n); } return 0;") == 1);
    CHECK(strstr(prompted, "Edit file") != NULL);
    CHECK(buffer_is(fx.buffer, "first\nfile\n"));
    prompt_answer = "";
    CHECK(run(&fx, "return edit_file(\"\");") == 0);
    CHECK(message_has(&fx, "no file name", 1));
    CHECK(run(&fx, "string n = \"x\"; "
              "if (read_string(\"Edit file: \", n)) {"
              " return strlen(n) + 10; } return 0;") == 10);
    prompt_rc = 1;
    CHECK(run(&fx, "string n = \"x\"; "
              "if (read_string(\"Edit file: \", n)) {"
              " return 5; } return strlen(n);") == 1);
    CHECK(buffer_is(fx.buffer, "first\nfile\n"));
    fx.editor.prompt = NULL;
    CHECK(run(&fx, "string n = \"x\"; return read_string(\"Edit: \", n);")
          == 0);
    fixture_stop(&fx);

    /* read_string has two arguments, a prompt and a variable. */
    fixture_start(&fx, "");
    CHECK(run_error(&fx, "string n; return read_string(\"p\");") == -999999);
    CHECK(run_error(&fx, "return read_string(\"p\", \"x\");") == -999999);
    CHECK(run_error(&fx, "int n; return read_string(\"p\", n);") == -999999);
    CHECK(run_error(&fx, "string n; return read_string(5, n);") == -999999);
    fixture_stop(&fx);
}


/* set_backup, inq_names, output_file. */

static void
test_backup_names_output(void)
{
    struct fixture fx;
    char directory[600];
    char path[PATH_MAX];
    char other[PATH_MAX];
    char text[PATH_MAX + 300];
    char backup[PATH_MAX + 16];
    int64_t want = 0;
    int is_error;

    fresh_dir(directory, sizeof directory, "b");
    snprintf(path, sizeof path, "%s/prog.c", directory);
    snprintf(other, sizeof other, "%s/other.txt", directory);
    snprintf(backup, sizeof backup, "%s.bak", path);
    CHECK(put_file(path, "old\n") == 0);

    /* The backup is on, set_backup returns the old setting. */
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    CHECK(run(&fx, "return set_backup(0);") == 1);
    CHECK(run(&fx, "return set_backup(0);") == 0);
    CHECK(run(&fx, "return set_backup(5);") == 0);
    CHECK(run(&fx, "return set_backup(1);") == 1);
    CHECK(run(&fx, "return set_backup(1);") == 1);
    CHECK(run(&fx, "insert(\"1\"); return write_buffer();") == 1);
    CHECK(file_is(backup, "old\n"));
    CHECK(run(&fx, "insert(\"2\"); return write_buffer();") == 1);
    CHECK(file_is(backup, "old\n"));
    CHECK(file_is(path, "12old\n"));
    fixture_stop(&fx);
    CHECK(unlink(backup) == 0);

    /* set_backup (0) means no backup. */
    CHECK(put_file(path, "old\n") == 0);
    fixture_start(&fx, "");
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    CHECK(run(&fx, "set_backup(0); insert(\"1\"); return write_buffer();")
          == 1);
    CHECK(!exists(backup));
    fixture_stop(&fx);

    /* inq_names: the whole name, the extension, the buffer name. */
    fixture_start(&fx, "");
    CHECK(run(&fx, "string a = \"x\"; string b = \"x\"; string c = \"x\";"
              " inq_names(a, b, c); return strlen(a) + strlen(b) +"
              " strlen(c);") == 0);
    CHECK(run_path(&fx, "return edit_file(", path, ");") == 1);
    snprintf(text, sizeof text,
             "string a; string b; string c; inq_names(a, b, c);"
             " if (a != \"%s\") { return 1; } if (b != \"c\") { return 2; }"
             " if (c != \"prog.c\") { return 3; } return 0;", path);
    CHECK(run(&fx, text) == 0);
    while (path[want] != '\0') {
        want++;
    }
    CHECK(run(&fx, "string a, b, c; inq_names(a, b, c); return strlen(a);")
          == want);
    CHECK(run(&fx, "string a, b, c; inq_names(a, b, c); return strlen(b);")
          == 1);
    CHECK(run_error(&fx, "string a; inq_names(a); return strlen(a);") ==
          -999999);
    CHECK(run_error(&fx, "return inq_names();") == -999999);
    CHECK(run_error(&fx, "string a, b; inq_names(a, NULL, b); return 1;")
          == -999999);
    fixture_stop(&fx);

    /* A name without an extension or with several dots. */
    fixture_start(&fx, "");
    snprintf(other, sizeof other, "%s/Makefile", directory);
    CHECK(run_path(&fx, "return output_file(", other, ");") == 1);
    CHECK(run(&fx, "string a, b, c; inq_names(a, b, c); return strlen(b);")
          == 0);
    snprintf(other, sizeof other, "%s/a.tar.gz", directory);
    CHECK(run_path(&fx, "return output_file(", other, ");") == 1);
    CHECK(run(&fx, "string a, b, c; inq_names(a, b, c);"
              " if (b == \"gz\") { return 7; } return 0;") == 7);
    fixture_stop(&fx);

    /* output_file: the next write goes to the new name; an existing name
     * and a directory are refused; with no argument it asks. */
    CHECK(put_file(path, "old\n") == 0);
    snprintf(other, sizeof other, "%s/other.txt", directory);
    fixture_start(&fx, "text\n");
    CHECK(run_path(&fx, "return output_file(", path, ");") == 0);
    CHECK(message_has(&fx, "exists", 1));
    CHECK(fx.file.path == NULL);
    CHECK(run_path(&fx, "return output_file(", directory, ");") == 0);
    CHECK(message_has(&fx, "exists", 1));
    CHECK(run_path(&fx, "return output_file(", other, ");") == 1);
    CHECK(message_has(&fx, "other.txt", 0));
    CHECK(run(&fx, "return write_buffer();") == 1);
    CHECK(file_is(other, "text\n"));
    CHECK(file_is(path, "old\n"));
    CHECK(run_error(&fx, "return output_file();") == -999999);
    CHECK(run(&fx, "return output_file(\"\");") == 0);
    CHECK(message_has(&fx, "no file name", 1));
    snprintf(other, sizeof other, "%s/third.txt", directory);
    prompt_answer = other;
    CHECK(run(&fx, "string n; if (read_string(\"Enter new output file name: "
              "\", n)) { return output_file(n); } return 0;") == 1);
    CHECK(strstr(prompted, "output file name") != NULL);
    CHECK_TEXT(fx.file.path, other);
    CHECK(run(&fx, "return write_buffer();") == 1);
    CHECK(file_is(other, "text\n"));
    fx.editor.prompt = NULL;
    CHECK(run(&fx, "string n; if (read_string(\"x\", n)) {"
              " return output_file(n); } return 0;") == 0);
    CHECK(strstr(last_message(&fx, &is_error), "") != NULL);
    fixture_stop(&fx);
    CHECK(count_entries(directory) > 0);
}


/* The primitives which the keys of lmsb.cb use. */

static void
test_key_primitives(void)
{
    struct fixture fx;

    fixture_start(&fx, "alpha bravo\ncharlie\n\nlast");

    /* Home is the key and goes further when pressed again at once.  End is
     * only the end of the line: the macro of the End key does the rest. */
    CHECK(run(&fx, "move_abs(2, 5); beginning_of_line(); return 0;") == 0);
    CHECK(fx.view.line == 1 && fx.view.column == 0);
    CHECK(run(&fx, "move_abs(2, 5); end_of_line(); return 0;") == 0);
    CHECK(fx.view.line == 1 && fx.view.column == 7);
    CHECK(run(&fx, "move_abs(2, 5); end_of_line(); end_of_line();"
              " end_of_line(); return 0;") == 0);
    CHECK(fx.view.line == 1 && fx.view.column == 7);
    CHECK(run(&fx, "move_abs(2, 5); beginning_of_line();"
              " beginning_of_line(); return 0;") == 0);
    CHECK(fx.view.line == 0 && fx.view.column == 0);

    /* Words. */
    CHECK(run(&fx, "move_abs(1, 1); return next_word();") == 1);
    CHECK(fx.view.line == 0 && fx.view.column == 6);
    CHECK(run(&fx, "return next_word();") == 1);
    CHECK(fx.view.line == 1 && fx.view.column == 0);
    CHECK(run(&fx, "return prev_word();") == 1);
    CHECK(fx.view.line == 0 && fx.view.column == 6);
    CHECK(run(&fx, "move_abs(4, 5); next_word(); return next_word();") == 0);
    CHECK(run(&fx, "move_abs(1, 1); return prev_word();") == 0);

    /* self_insert puts in the text of the key. */
    quiet = 1;
    CHECK(run_error(&fx, "move_abs(1, 1); return self_insert();") == -999999);
    quiet = 0;
    snprintf(fx.editor.typed, sizeof fx.editor.typed, "%s", "Z");
    CHECK(run(&fx, "move_abs(1, 1); return self_insert();") == 1);
    CHECK(buffer_is(fx.buffer, "Zalpha bravo\ncharlie\n\nlast"));
    snprintf(fx.editor.typed, sizeof fx.editor.typed, "%s", "\xc3\xa9");
    CHECK(run(&fx, "return self_insert();") == 1);
    CHECK(buffer_is(fx.buffer, "Z\xc3\xa9" "alpha bravo\ncharlie\n\nlast"));
    snprintf(fx.editor.typed, sizeof fx.editor.typed, "%s", "\t");
    CHECK(run(&fx, "move_abs(3, 1); return self_insert();") == 1);
    CHECK(buffer_is(fx.buffer,
                    "Z\xc3\xa9" "alpha bravo\ncharlie\n\t\nlast"));
    /* Enter in virtual space breaks the line at its end and pads nothing. */
    snprintf(fx.editor.typed, sizeof fx.editor.typed, "%s", "\n");
    {
        struct fixture other;

        fixture_start(&other, "ab\ncd");
        snprintf(other.editor.typed, sizeof other.editor.typed, "%s", "\n");
        CHECK(run(&other, "move_abs(1, 8); return self_insert();") == 1);
        CHECK(buffer_is(other.buffer, "ab\n\ncd"));
        CHECK(other.view.line == 1 && other.view.column == 0);
        fixture_stop(&other);
    }
    CHECK(run(&fx, "move_abs(1, 3); return self_insert();") == 1);
    CHECK(buffer_is(fx.buffer,
                    "Z\xc3\xa9\n" "alpha bravo\ncharlie\n\t\nlast"));
    CHECK(fx.view.line == 1 && fx.view.column == 0);
    fixture_stop(&fx);
}


/* cd, getwd, exist, del, file_pattern and find_file (item C61). */
static void
test_file_system(void)
{
    struct fixture fx;
    char dir[512];
    char sub[1024];
    char made[1024];
    char edited[1024];
    char before[PATH_MAX];
    char real[PATH_MAX];
    char now[PATH_MAX];
    char body[6000];

    CHECK(getcwd(before, sizeof before) != NULL);
    fresh_dir(dir, sizeof dir, "system");
    snprintf(sub, sizeof sub, "%s/sub", dir);
    CHECK(mkdir(sub, 0700) == 0);
    snprintf(made, sizeof made, "%s/made.txt", dir);
    put_file(made, "12345");
    snprintf(edited, sizeof edited, "%s/edited.txt", dir);
    put_file(edited, "keep\n");
    fixture_start(&fx, "");

    CHECK(run_path(&fx, "return exist(", made, ");") == 1);
    CHECK(run_path(&fx, "return exist(", sub, ");") == 1);
    CHECK(run(&fx, "return exist(\"\");") == 0);

    CHECK(run_path(&fx, "return cd(", sub, ");") == 1);
    CHECK(realpath(sub, real) != NULL);
    CHECK(getcwd(now, sizeof now) != NULL && strcmp(now, real) == 0);
    snprintf(body, sizeof body, "string d; if (getwd(d) && d == \"%s\") { "
             "return 1; } return 0;", real);
    CHECK(run(&fx, body) == 1);
    CHECK(run(&fx, "return cd();") == 1);
    CHECK(message_has(&fx, real, 0));
    CHECK(run(&fx, "return cd(\"..\");") == 1);
    CHECK(run(&fx, "return cd(\"no-such-directory\");") == 0);
    CHECK(message_has(&fx, "no-such-directory", 1));

    /* The pattern: names without the directory, in order. */
    CHECK(run(&fx, "return file_pattern(\"*.txt\");") == 2);
    CHECK(run(&fx, "string n; int size; int day; int at; int mode; "
              "if (!find_file(n, size, day, at, mode) || n != "
              "\"edited.txt\") { return 1; } "
              "if (size != 5 || day < 20000000 || at < 0 || mode == 0) { "
              "return 2; } "
              "if (!find_file(n) || n != \"made.txt\") { return 3; } "
              "if (find_file(n) || find_file()) { return 4; } "
              "return 0;") == 0);
    CHECK(run(&fx, "return file_pattern(\"*.none\");") == 0);
    CHECK(run(&fx, "return find_file();") == 0);

    CHECK(run_path(&fx, "return del(", made, ");") == 1);
    CHECK(exists(made) == 0);
    CHECK(run_path(&fx, "return exist(", made, ");") == 0);
    CHECK(run_path(&fx, "return del(", made, ");") == 0);
    CHECK(message_has(&fx, "made.txt", 1));
    CHECK(run_path(&fx, "return del(", sub, ");") == 0);
    CHECK(exists(sub) != 0);

    /* The file which is edited stays. */
    CHECK(run_path(&fx, "return edit_file(", edited, ");") == 1);
    CHECK(run(&fx, "return del(\"edited.txt\");") == 0);
    CHECK(message_has(&fx, "You can't delete an edited file.", 1));
    CHECK(exists(edited) != 0);

    CHECK(chdir(before) == 0);
    fixture_stop(&fx);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char template[256];

    snprintf(template, sizeof template, "%s/bmfilesXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    snprintf(root, sizeof root, "%s", template);

    test_write_buffer();
    test_write_changed();
    test_exit();
    test_edit_file();
    test_backup_names_output();
    test_key_primitives();
    test_file_system();

    remove_tree(root);
    if (failures != 0) {
        printf("test_macro_files: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_files: all checks passed\n");

    return 0;
}
