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
 * Unit test of the directory editor (worklist C44): the primitives of
 * src/macro_dir.c (every one with success and failure, the failures made by
 * a table of system calls which fails on demand), the safety of delete_file
 * and copy_file, and the module macros/dired.cb driven by scripted keys (the
 * layout of the buffer, marks, deletion with y and n, rename, copy, make
 * directory, refresh, narrow, sort, up, opening files, the read only flag),
 * a model test with random key sequences, a big directory and odd names.
 * No display is needed and nothing depends on the clock: the time zone is
 * UTC, the times are set on the files and the owner is a fixed name.  Files
 * are made in a directory which mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "macro_dialog.h"
#include "macro_dir.h"
#include "remname.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <dirent.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static char dirs[1][PATH_MAX];
static char user_path[PATH_MAX * 2];
static char tree[PATH_MAX * 2];

/* The system calls of the test: the real ones, except that every owner has
 * the same name, a directory is 4096 bytes long, and a call can be made to
 * fail on demand (two failures can be waiting at once). */
static struct dir_ops fake;

struct injection {
    const char *call;
    const char *path;
    int after;
    int number;
};

static struct injection injections[2];
static int calls_seen;


/* Whether the call "name" with this path must fail now: it is the call
 * chosen, the path contains the text chosen (any path if it is empty), and it
 * is the use which was counted down to.  Each failure happens once. */
static int
failing(const char *name, const char *path)
{
    size_t i;

    for (i = 0; i < 2; i++) {
        struct injection *one = &injections[i];

        if (one->call == NULL || one->after < 0 ||
            strcmp(name, one->call) != 0) {
            continue;
        }
        if (path != NULL && strstr(path, one->path) == NULL) {
            continue;
        }
        if (one->after > 0) {
            one->after--;
            continue;
        }
        one->after = -1;
        calls_seen++;
        errno = one->number;

        return 1;
    }

    return 0;
}


static int
fake_lstat(const char *path, struct stat *info)
{
    int rc;

    if (failing("lstat", path) != 0) {
        return -1;
    }
    rc = macro_dir_real_ops()->lstat(path, info);
    if (rc == 0) {
        info->st_uid = 1000;
        if (S_ISDIR(info->st_mode) != 0) {
            info->st_size = 4096;
        }
        if (S_ISLNK(info->st_mode) != 0) {
            info->st_mtime = 1580000000;
        }
    }

    return rc;
}


static int
fake_stat(const char *path, struct stat *info)
{
    if (failing("stat", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->stat(path, info);
}


static DIR *
fake_opendir(const char *path)
{
    if (failing("opendir", path) != 0) {
        return NULL;
    }

    return macro_dir_real_ops()->opendir(path);
}


static struct dirent *
fake_readdir(DIR *dir)
{
    if (failing("readdir", NULL) != 0) {
        return NULL;
    }

    return macro_dir_real_ops()->readdir(dir);
}


static int
fake_rename(const char *from, const char *to)
{
    if (failing("rename", from) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->rename(from, to);
}


static int
fake_mkdir(const char *path, mode_t mode)
{
    if (failing("mkdir", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->mkdir(path, mode);
}


static int
fake_unlink(const char *path)
{
    if (failing("unlink", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->unlink(path);
}


static int
fake_rmdir(const char *path)
{
    if (failing("rmdir", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->rmdir(path);
}


static int
fake_chmod(const char *path, mode_t mode)
{
    if (failing("chmod", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->chmod(path, mode);
}


static ssize_t
fake_readlink(const char *path, char *text, size_t size)
{
    if (failing("readlink", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->readlink(path, text, size);
}


static int
fake_symlink(const char *target, const char *path)
{
    if (failing("symlink", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->symlink(target, path);
}


static int
fake_open(const char *path, int flags, mode_t mode)
{
    if (failing("open", path) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->open(path, flags, mode);
}


static ssize_t
fake_read(int fd, void *bytes, size_t length)
{
    if (failing("read", NULL) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->read(fd, bytes, length);
}


static ssize_t
fake_write(int fd, const void *bytes, size_t length)
{
    if (failing("write", NULL) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->write(fd, bytes, length);
}


static int
fake_close(int fd)
{
    if (failing("close", NULL) != 0) {
        return -1;
    }

    return macro_dir_real_ops()->close(fd);
}


static int
fake_owner(uid_t user, char *name, size_t size)
{
    LMSB_UNUSED(user);
    snprintf(name, size, "tester");

    return 0;
}


/* Make "call" fail at its "after"-th use (0 is the next use) with an errno;
 * "" takes the failures away. */
static void
make_fail(const char *call, int after, int number)
{
    memset(injections, 0, sizeof injections);
    injections[0].call = call[0] == '\0' ? NULL : call;
    injections[0].path = "";
    injections[0].after = after;
    injections[0].number = number;
    calls_seen = 0;
}


/* The same, for the paths which contain the text only. */
static void
make_fail_on(const char *call, const char *path, int number)
{
    make_fail(call, 0, number);
    injections[0].path = path;
}


/* A second failure, which waits as well. */
static void
add_fail_on(const char *call, const char *path, int number)
{
    injections[1].call = call;
    injections[1].path = path;
    injections[1].after = 0;
    injections[1].number = number;
}


/* Files. */

static void
path_in(char *out, size_t size, const char *directory, const char *name)
{
    int length = snprintf(out, size, "%s/%s", directory, name);

    if (length < 0 || conv_size(length) >= size) {
        out[0] = '\0';
    }
}


/* Make a file with the text, the mode and the time (seconds since 1970). */
static void
put_file(const char *path, const char *text, mode_t mode, long when)
{
    FILE *file = fopen(path, "wb");
    struct timeval times[2];

    CHECK(file != NULL);
    if (file == NULL) {
        return;
    }
    fputs(text, file);
    CHECK(fclose(file) == 0);
    CHECK(chmod(path, mode) == 0);
    times[0].tv_sec = when;
    times[0].tv_usec = 0;
    times[1] = times[0];
    CHECK(utimes(path, times) == 0);
}


static void
set_time(const char *path, long when)
{
    struct timeval times[2];

    times[0].tv_sec = when;
    times[0].tv_usec = 0;
    times[1] = times[0];
    CHECK(utimes(path, times) == 0);
}


static void
make_dir(const char *path, mode_t mode)
{
    CHECK(mkdir(path, 0700) == 0);
    CHECK(chmod(path, mode) == 0);
}


/* The text of a file, in a static copy; "(none)" if there is no file. */
static const char *
file_text(const char *path)
{
    static char copy[8192];
    FILE *file = fopen(path, "rb");
    size_t got;

    if (file == NULL) {
        snprintf(copy, sizeof copy, "(none)");

        return copy;
    }
    got = fread(copy, 1, sizeof copy - 1, file);
    copy[got] = '\0';
    fclose(file);

    return copy;
}


static int
exists(const char *path)
{
    struct stat info;

    return lstat(path, &info) == 0;
}


/* The known tree.  The times are in January 2020, UTC.
 *   a.txt     6 bytes   mode 0644   2020-01-02 03:04
 *   b.c       0 bytes   mode 0644   2020-01-01 00:00
 *   ro.txt    3 bytes   mode 0444   2020-03-05 06:07
 *   sub/      4096      mode 0755   2020-01-03 00:00   (inner.txt in it)
 *   link      a symbolic link to a.txt
 *   .hidden   1 byte    mode 0600   2020-02-02 02:02
 */
static void
make_tree(void)
{
    char path[PATH_MAX * 2];
    char inner[PATH_MAX * 3];

    path_in(tree, sizeof tree, root, "tree");
    make_dir(tree, 0755);
    path_in(path, sizeof path, tree, "a.txt");
    put_file(path, "hello\n", 0644, 1577934240);
    path_in(path, sizeof path, tree, "b.c");
    put_file(path, "", 0644, 1577836800);
    path_in(path, sizeof path, tree, "ro.txt");
    put_file(path, "ro\n", 0444, 1583388420);
    path_in(path, sizeof path, tree, "sub");
    make_dir(path, 0755);
    path_in(inner, sizeof inner, path, "inner.txt");
    put_file(inner, "inner\n", 0644, 1577923200);
    set_time(path, 1578009600);
    path_in(path, sizeof path, tree, "link");
    CHECK(symlink("a.txt", path) == 0);
    path_in(path, sizeof path, tree, ".hidden");
    put_file(path, "h", 0600, 1580608920);
}


/* The editor. */

static void
start(void)
{
    char message[EDITOR_MESSAGE];

    CHECK(tmp_make_root("dired") == 0);
    setenv("TZ", "UTC", 1);
    tzset();
    fake = *macro_dir_real_ops();
    fake.lstat = fake_lstat;
    fake.stat = fake_stat;
    fake.opendir = fake_opendir;
    fake.readdir = fake_readdir;
    fake.rename = fake_rename;
    fake.mkdir = fake_mkdir;
    fake.unlink = fake_unlink;
    fake.rmdir = fake_rmdir;
    fake.chmod = fake_chmod;
    fake.readlink = fake_readlink;
    fake.symlink = fake_symlink;
    fake.open = fake_open;
    fake.read = fake_read;
    fake.write = fake_write;
    fake.close = fake_close;
    fake.owner = fake_owner;
    macro_dir_set_ops(&fake);
    snprintf(user_path, sizeof user_path, "%s/keys.txt", root);
    CHECK(editor_init(&editor, 100, 30) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    make_tree();
}


static void
finish(void)
{
    macro_dir_set_ops(NULL);
    macro_dialog_free(&dialogs);
    editor_free(&editor);
    tmp_remove_tree(root);
}


/* Run a command of the macro language; returns zero if it ran without an
 * error of the macro.  The integer it gave goes into *number. */
static int
run(const char *command, int64_t *number)
{
    struct macro_value result;
    struct macro_error error;
    int rc;

    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    rc = macro_execute(editor.engine, command, &result, &error);
    if (rc != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    if (number != NULL) {
        *number = RESULT_IS_NUMBER(result) ? result.i : -99;
    }
    macro_value_clear(&result);

    return rc;
}


static int64_t
value_of(const char *command)
{
    int64_t number = -99;

    run(command, &number);

    return number;
}


/* The string which a command gives, in a static copy. */
static const char *
string_of(const char *command)
{
    static char copy[600000];
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    snprintf(copy, sizeof copy, "(error)");
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    } else if (result.type == MACRO_STRING) {
        snprintf(copy, sizeof copy, "%s", result.s);
    }
    macro_value_clear(&result);

    return copy;
}


/* The text of the buffer, in a static copy. */
static const char *
text_now(void)
{
    static char copy[600000];
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);

    if (bytes == NULL) {
        copy[0] = '\0';

        return copy;
    }
    if (length >= sizeof copy) {
        length = sizeof copy - 1;
    }
    memcpy(copy, bytes, length);
    copy[length] = '\0';
    free(bytes);

    return copy;
}


/* The last message, as text (error or not). */
static const char *
last_message(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    if (count == 0) {
        return editor.message;
    }

    return macro_message_text(editor.engine, count - 1, &is_error);
}


/* Helpers written in the macro language: the position of the cursor, the
 * name of the current buffer and the count of windows. */
static const char *const helper_module =
    "module th {\n"
    "    int line(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "\n"
    "        inq_position(l, c);\n"
    "        return l;\n"
    "    }\n"
    "\n"
    "    int column(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "\n"
    "        inq_position(l, c);\n"
    "        return c;\n"
    "    }\n"
    "\n"
    "    bool named(string want)\n"
    "    {\n"
    "        string full;\n"
    "        string extension;\n"
    "        string name;\n"
    "\n"
    "        inq_names(full, extension, name);\n"
    "        return name == want;\n"
    "    }\n"
    "\n"
    "    bool has_buffer(string want)\n"
    "    {\n"
    "        return find_buffer(want) != 0;\n"
    "    }\n"
    "\n"
    "    string bname(void)\n"
    "    {\n"
    "        string full;\n"
    "        string extension;\n"
    "        string name;\n"
    "\n"
    "        inq_names(full, extension, name);\n"
    "        return name;\n"
    "    }\n"
    "\n"
    "    bool read_only(void)\n"
    "    {\n"
    "        return inq_read_only();\n"
    "    }\n"
    "\n"
    "    int windows(void)\n"
    "    {\n"
    "        return inq_window_count();\n"
    "    }\n"
    "\n"
    "    string error_text(void)\n"
    "    {\n"
    "        string text;\n"
    "\n"
    "        if (dired::lay_reason != \"\") {\n"
    "            return dired::lay_reason;\n"
    "        }\n"
    "        inq_dir_error(text);\n"
    "        return text;\n"
    "    }\n"
    "\n"
    "    string col(string path, int flags, int which)\n"
    "    {\n"
    "        list a;\n"
    "        list b;\n"
    "        list c;\n"
    "        list d;\n"
    "        list e;\n"
    "        int n;\n"
    "\n"
    "        n = dir_list(path, a, b, c, d, e, flags);\n"
    "        if (n < 0) {\n"
    "            return \"ERR\";\n"
    "        }\n"
    "        if (which == 1) {\n"
    "            return list_join(a, \"|\");\n"
    "        }\n"
    "        if (which == 2) {\n"
    "            return list_join(b, \"|\");\n"
    "        }\n"
    "        if (which == 3) {\n"
    "            return list_join(c, \"|\");\n"
    "        }\n"
    "        if (which == 4) {\n"
    "            return list_join(d, \"|\");\n"
    "        }\n"
    "        return list_join(e, \"|\");\n"
    "    }\n"
    "\n"
    "    int count(string path, int flags)\n"
    "    {\n"
    "        list a;\n"
    "        list b;\n"
    "        list c;\n"
    "        list d;\n"
    "        list e;\n"
    "\n"
    "        return dir_list(path, a, b, c, d, e, flags);\n"
    "    }\n"
    "\n"
    "    string fields(string path)\n"
    "    {\n"
    "        list f;\n"
    "\n"
    "        if (!file_stat(path, f)) {\n"
    "            return \"ERR\";\n"
    "        }\n"
    "        return list_join(f, \"|\");\n"
    "    }\n"
    "\n"
    "    void kill_dired(string path)\n"
    "    {\n"
    "        int id;\n"
    "\n"
    "        id = find_buffer(\"dired: \" + path);\n"
    "        if (id != 0) {\n"
    "            set_buffer(id);\n"
    "            delete_curr_buffer();\n"
    "        }\n"
    "    }\n"
    "\n"
    "    void show_buffer(string name)\n"
    "    {\n"
    "        set_buffer(find_buffer(name));\n"
    "    }\n"
    "\n"
    "    void close_window(void)\n"
    "    {\n"
    "        delete_window(inq_window());\n"
    "    }\n"
    "\n"
    "    int buffers(void)\n"
    "    {\n"
    "        return inq_buffer_count();\n"
    "    }\n"
    "\n"
    "    string layout(string path, int flags, string pattern, string on,\n"
    "                  string om)\n"
    "    {\n"
    "        string text;\n"
    "        int n;\n"
    "\n"
    "        n = dired::layout(path, flags, pattern, on, om);\n"
    "        if (n < 0) {\n"
    "            return \"ERR\";\n"
    "        }\n"
    "        sprintf(text, \"#%s#%s#%d#%d#%d\", dired::lay_names,\n"
    "                dired::lay_marks, dired::lay_column, n,\n"
    "                list_count(dired::lay_chunks));\n"
    "        return list_join(dired::lay_chunks, \"\") + text;\n"
    "    }\n"
    "\n"
    "    string chunk_sizes(string path, int flags)\n"
    "    {\n"
    "        string text;\n"
    "        int i;\n"
    "        int bad;\n"
    "\n"
    "        if (dired::layout(path, flags, \"\", \"\", \"\") < 0) {\n"
    "            return \"ERR\";\n"
    "        }\n"
    "        bad = 0;\n"
    "        i = 1;\n"
    "        while (i <= list_count(dired::lay_chunks)) {\n"
    "            text = list_get(dired::lay_chunks, i);\n"
    "            if (substr(text, strlen(text), 1) != \"\\n\") {\n"
    "                bad++;\n"
    "            }\n"
    "            i++;\n"
    "        }\n"
    "        sprintf(text, \"%d %d\", list_count(dired::lay_chunks), bad);\n"
    "        return text;\n"
    "    }\n"
    "\n"
    "    string pick(string names, string marks, string kind)\n"
    "    {\n"
    "        list picked;\n"
    "        string text;\n"
    "\n"
    "        picked = dired::pick(names, marks, kind);\n"
    "        sprintf(text, \"%d:\", list_count(picked));\n"
    "        return text + list_join(picked, \"|\");\n"
    "    }\n"
    "\n"
    "    string mark_match(string pattern, string names, string marks)\n"
    "    {\n"
    "        string text;\n"
    "\n"
    "        sprintf(text, \"%d:\", dired::mark_match(pattern, names, marks));\n"
    "        return text + dired::mark_result;\n"
    "    }\n"
    "\n"
    "    string absolute(string path)\n"
    "    {\n"
    "        return dir_absolute(path);\n"
    "    }\n"
    "\n"
    "    void open_named(string path)\n"
    "    {\n"
    "        dired::open_named(path, true);\n"
    "    }\n"
    "}\n";


static void
load_helpers(void)
{
    struct macro_error error;

    CHECK(macro_load_string(editor.engine, "th.cb", helper_module,
                            strlen(helper_module), &error) == 0);
}


/* Keys. */

static void
send(const char *name, const char *text)
{
    editor_key(&editor, name, text, 0);
}


/* Press the keys of a string, one for each character. */
static void
press(const char *chars)
{
    size_t i;

    macro_message_clear(editor.engine);
    for (i = 0; chars[i] != '\0'; i++) {
        char one[2];

        one[0] = chars[i];
        one[1] = '\0';
        if (chars[i] == ' ') {
            send("space", " ");
        } else {
            send(one, one);
        }
    }
}


/* Queue the keys which empty the field of a prompt (Ctrl-U). */
static void
clear_field(void)
{
    script_key(&script, "Ctrl-u", "\025", MOD_CTRL);
}


/* Queue the answer of a prompt: the field is emptied first, then the text and
 * Enter come. */
static void
answer(const char *text)
{
    script_reset(&script);
    clear_field();
    script_type(&script, text);
    script_key(&script, "Enter", "\r", 0);
}


/* Queue the answer of a question of one key. */
static void
answer_key(const char *key)
{
    script_reset(&script);
    script_key(&script, key, key, 0);
}


/* Queue several answers one after the other: each is "y" or "n" for a
 * question, or text for a prompt when it is longer. */
static void
answers(const char *const *list, size_t count)
{
    size_t i;

    script_reset(&script);
    for (i = 0; i < count; i++) {
        if (strlen(list[i]) == 1) {
            script_key(&script, list[i], list[i], 0);
        } else {
            clear_field();
            script_type(&script, list[i]);
            script_key(&script, "Enter", "\r", 0);
        }
    }
}


/* The current line of the cursor, from 1. */
static int64_t
line_now(void)
{
    return value_of("th::line");
}


static int64_t
column_now(void)
{
    return value_of("th::column");
}


/* A command made from a format, run with value_of or string_of. */
static int64_t call(const char *format, ...)
    __attribute__((format(printf, 1, 2)));
static const char *scall(const char *format, ...)
    __attribute__((format(printf, 1, 2)));


static int64_t
call(const char *format, ...)
{
    char command[PATH_MAX * 8];
    va_list args;

    va_start(args, format);
    vsnprintf(command, sizeof command, format, args);
    va_end(args);

    return value_of(command);
}


static const char *
scall(const char *format, ...)
{
    char command[PATH_MAX * 8];
    va_list args;

    va_start(args, format);
    vsnprintf(command, sizeof command, format, args);
    va_end(args);

    return string_of(command);
}


/* A path inside the tree (four are kept at once). */
static const char *
pth(const char *name)
{
    static char paths[4][PATH_MAX * 3];
    static int next;
    char *out = paths[next];

    next = (next + 1) % 4;
    snprintf(out, sizeof paths[0], "%.4000s/%.4000s", tree, name);

    return out;
}


/* The reason of the last failure. */
static const char *
reason(void)
{
    return string_of("th::error_text");
}


/* Whether a text contains another. */
static int
has(const char *text, const char *part)
{
    return strstr(text, part) != NULL;
}


/* The primitives of the files. */

static void
test_dir_list(void)
{
    char big[PATH_MAX * 2];

    /* Names, sorted by bytes; the names with a dot only with flag 1. */
    CHECK_TEXT(scall("th::col \"%s\" 0 1", tree),
               "a.txt|b.c|link|ro.txt|sub");
    CHECK_TEXT(scall("th::col \"%s\" 1 1", tree),
               ".hidden|a.txt|b.c|link|ro.txt|sub");
    CHECK_TEXT(scall("th::col \"%s\" 17 1", tree),
               ".|..|.hidden|a.txt|b.c|link|ro.txt|sub");
    CHECK(call("th::count \"%s\" 0", tree) == 5);
    CHECK(call("th::count \"%s\" 1", tree) == 6);
    CHECK(call("th::count \"%s\" 17", tree) == 8);

    /* A flags number out of the range 0 to 255 is clamped. */
    CHECK(call("th::count \"%s\" 100000", tree) == 8);
    CHECK(call("th::count \"%s\" -5", tree) == 5);
    CHECK_TEXT(scall("th::col \"%s\" 1 2", tree),
               "-rw-------|-rw-r--r--|-rw-r--r--|lrwxrwxrwx|-r--r--r--|"
               "drwxr-xr-x");
    CHECK_TEXT(scall("th::col \"%s\" 1 3", tree),
               "tester|tester|tester|tester|tester|tester");
    CHECK_TEXT(scall("th::col \"%s\" 1 4", tree), "1|6|0|5|3|4096");
    CHECK_TEXT(scall("th::col \"%s\" 1 5", tree),
               "2020-02-02 02:02|2020-01-02 03:04|2020-01-01 00:00|"
               "2020-01-26 00:53|2020-03-05 06:07|2020-01-03 00:00");

    /* Directories first (flag 2), then the sorts: time (4), size (8) and
     * extension (12), each with the name for equal keys. */
    CHECK_TEXT(scall("th::col \"%s\" 3 1", tree),
               "sub|.hidden|a.txt|b.c|link|ro.txt");
    CHECK_TEXT(scall("th::col \"%s\" 5 1", tree),
               "ro.txt|.hidden|link|sub|a.txt|b.c");
    CHECK_TEXT(scall("th::col \"%s\" 4 1", tree),
               "ro.txt|link|sub|a.txt|b.c");
    CHECK_TEXT(scall("th::col \"%s\" 7 1", tree),
               "sub|ro.txt|.hidden|link|a.txt|b.c");
    CHECK_TEXT(scall("th::col \"%s\" 9 1", tree),
               "sub|a.txt|link|ro.txt|.hidden|b.c");
    CHECK_TEXT(scall("th::col \"%s\" 13 1", tree),
               ".hidden|link|sub|b.c|a.txt|ro.txt");
    CHECK_TEXT(scall("th::col \"%s\" 8 1", tree),
               "sub|a.txt|link|ro.txt|b.c");
    CHECK_TEXT(scall("th::col \"%s\" 15 1", tree),
               "sub|.hidden|link|b.c|a.txt|ro.txt");

    /* A path which is not a directory, and one which is not there. */
    CHECK(call("th::count \"%s\" 0", pth("a.txt")) == -1);
    CHECK(has(reason(), "Not a directory"));
    CHECK(call("th::count \"%s\" 0", pth("missing")) == -1);
    CHECK(has(reason(), "No such file"));
    CHECK_TEXT(scall("th::col \"%s\" 0 1", pth("missing")), "ERR");

    /* The system calls fail. */
    make_fail("opendir", 0, EACCES);
    CHECK(call("th::count \"%s\" 0", tree) == -1);
    CHECK(has(reason(), "Permission denied"));
    make_fail("readdir", 0, EIO);
    CHECK(call("th::count \"%s\" 0", tree) == -1);
    CHECK(has(reason(), "Input/output error"));
    make_fail_on("lstat", "/b.c", EACCES);
    CHECK_TEXT(scall("th::col \"%s\" 0 2", tree),
               "-rw-r--r--|?---------|lrwxrwxrwx|-r--r--r--|drwxr-xr-x");
    make_fail("", 0, 0);

    /* A name which sorts as bytes: capitals before small letters, and a name
     * with UTF-8 after the ASCII ones. */
    put_file(pth("B"), "", 0644, 1577836800);
    put_file(pth("\xc3\xa9"), "", 0644, 1577836800);
    CHECK_TEXT(scall("th::col \"%s\" 0 1", tree),
               "B|a.txt|b.c|link|ro.txt|sub|\xc3\xa9");
    CHECK(unlink(pth("B")) == 0);
    CHECK(unlink(pth("\xc3\xa9")) == 0);

    /* A name of 255 bytes. */
    memset(big, 'n', 255);
    big[255] = '\0';
    put_file(pth(big), "", 0644, 1577836800);
    CHECK(has(scall("th::col \"%s\" 0 1", tree), big));
    CHECK(unlink(pth(big)) == 0);

    /* The special bits of the mode. */
    CHECK(chmod(pth("b.c"), 04755) == 0);
    CHECK(chmod(pth("a.txt"), 02644) == 0);
    CHECK(chmod(pth("ro.txt"), 01644) == 0);
    CHECK_TEXT(scall("th::col \"%s\" 0 2", tree),
               "-rw-r-Sr--|-rwsr-xr-x|lrwxrwxrwx|-rw-r--r-T|drwxr-xr-x");
    CHECK(chmod(pth("b.c"), 04644) == 0);
    CHECK(chmod(pth("a.txt"), 02745) == 0);
    CHECK(chmod(pth("ro.txt"), 01755) == 0);
    CHECK_TEXT(scall("th::col \"%s\" 0 2", tree),
               "-rwxr-Sr-x|-rwSr--r--|lrwxrwxrwx|-rwxr-xr-t|drwxr-xr-x");
    CHECK(chmod(pth("b.c"), 0644) == 0);
    CHECK(chmod(pth("a.txt"), 0644) == 0);
    CHECK(chmod(pth("ro.txt"), 0444) == 0);
}



/* A run which must give an error of the macro, with this text in it. */
static int
fails_with(const char *command, const char *text)
{
    struct macro_value result;
    struct macro_error error;
    int rc;

    memset(&result, 0, sizeof result);
    rc = macro_execute(editor.engine, command, &result, &error);
    macro_value_clear(&result);

    return rc != 0 && strstr(error.message, text) != NULL;
}


static void
test_file_stat(void)
{
    char cwd[PATH_MAX];

    CHECK_TEXT(scall("th::fields \"%s\"", pth("a.txt")),
               "a.txt|6|-rw-r--r--|tester|2020-01-02 03:04|-||-");
    CHECK_TEXT(scall("th::fields \"%s\"", pth("link")),
               "link|5|lrwxrwxrwx|tester|2020-01-26 00:53|l|a.txt|-");
    CHECK_TEXT(scall("th::fields \"%s\"", pth("sub")),
               "sub|4096|drwxr-xr-x|tester|2020-01-03 00:00|d||d");
    CHECK_TEXT(scall("th::fields \"%s/\"", pth("sub")),
               "sub|4096|drwxr-xr-x|tester|2020-01-03 00:00|d||d");
    CHECK(symlink("nowhere", pth("dangling")) == 0);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("dangling")),
               "dangling|7|lrwxrwxrwx|tester|2020-01-26 00:53|l|nowhere|?");
    CHECK(unlink(pth("dangling")) == 0);
    CHECK(symlink("sub", pth("tosub")) == 0);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("tosub")),
               "tosub|3|lrwxrwxrwx|tester|2020-01-26 00:53|l|sub|d");
    CHECK(unlink(pth("tosub")) == 0);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("missing")), "ERR");
    CHECK(has(reason(), "No such file"));
    CHECK_TEXT(scall("th::fields \"\""), "ERR");
    CHECK(has(reason(), "no file name"));
    make_fail("lstat", 0, EACCES);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("a.txt")), "ERR");
    CHECK(has(reason(), "Permission denied"));

    /* A link which cannot be read has an empty target; one whose target
     * cannot be looked at leads nowhere. */
    make_fail("readlink", 0, EIO);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("link")),
               "link|5|lrwxrwxrwx|tester|2020-01-26 00:53|l||-");
    make_fail("stat", 0, EIO);
    CHECK_TEXT(scall("th::fields \"%s\"", pth("link")),
               "link|5|lrwxrwxrwx|tester|2020-01-26 00:53|l|a.txt|?");
    make_fail("", 0, 0);

    /* The whole name of a path. */
    CHECK_TEXT(scall("th::absolute \"/a/b/../c/./d/\""), "/a/c/d");
    CHECK_TEXT(scall("th::absolute \"//a///b\""), "/a/b");
    CHECK_TEXT(scall("th::absolute \"/..\""), "/");
    CHECK_TEXT(scall("th::absolute \"/a/../../..\""), "/");
    CHECK_TEXT(scall("th::absolute \"/\""), "/");
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    CHECK(chdir(tree) == 0);
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    CHECK_TEXT(scall("th::absolute \"\""), cwd);
    CHECK_TEXT(scall("th::absolute \".\""), cwd);
    CHECK_TEXT(scall("th::absolute \"sub\""), pth("sub"));
    CHECK_TEXT(scall("th::absolute \"sub/../a.txt\""), pth("a.txt"));
    CHECK(chdir("/") == 0);
}


/* The primitive is_remote_name, which the macros of the remote files use,
 * agrees with the C test remote_is_name. */
static void
test_remote_name(void)
{
    CHECK(call("is_remote_name \"/ssh:host:/a\"") == 1);
    CHECK(call("is_remote_name \"/ssh:user@host:/a/b\"") == 1);
    CHECK(call("is_remote_name \"/ssh:host:\"") == 1);
    CHECK(call("is_remote_name \"/ssh:host\"") == 0);
    CHECK(call("is_remote_name \"/ssh:\"") == 0);
    CHECK(call("is_remote_name \"/SSH:host:/a\"") == 0);
    CHECK(call("is_remote_name \"/a/ssh:host:/b\"") == 0);
    CHECK(call("is_remote_name \"\"") == 0);
    CHECK(call("is_remote_name \"/ssh:host:/a\"") ==
          remote_is_name("/ssh:host:/a"));
    CHECK(call("is_remote_name \"/ssh:host\"") ==
          remote_is_name("/ssh:host"));
}


static void
test_match(void)
{
    CHECK(call("dir_match \"*.c\" \"b.c\"") == 1);
    CHECK(call("dir_match \"*.c\" \"a.txt\"") == 0);
    CHECK(call("dir_match \"?.c\" \"b.c\"") == 1);
    CHECK(call("dir_match \"?.c\" \"bb.c\"") == 0);
    CHECK(call("dir_match \"[ab].*\" \"a.txt\"") == 1);
    CHECK(call("dir_match \"[ab].*\" \"c.txt\"") == 0);
    CHECK(call("dir_match \"a\" \"data\"") == 1);
    CHECK(call("dir_match \"A\" \"data\"") == 0);
    CHECK(call("dir_match \"x\" \"data\"") == 0);
    CHECK(call("dir_match \"\" \"anything\"") == 1);
    CHECK(call("dir_match \"*\" \"\"") == 1);
    CHECK(call("dir_match \"*\" \".hidden\"") == 1);
    CHECK(call("dir_match \"?hidden\" \".hidden\"") == 1);
    CHECK(call("dir_match \"t*t\" \"a.txt\"") == 0);
    CHECK(call("dir_match \"*t\" \"a.txt\"") == 1);
}


static void
test_make_directory(void)
{
    struct stat info;

    CHECK(umask(022) != 0xffff);
    CHECK(call("make_directory \"%s\" 0", pth("new")) == 1);
    CHECK(lstat(pth("new"), &info) == 0 && S_ISDIR(info.st_mode) != 0);
    CHECK((info.st_mode & 0777) == 0755);
    CHECK(call("make_directory \"%s\" 0", pth("new")) == 0);
    CHECK(has(reason(), "File exists"));
    CHECK(call("make_directory \"%s\" 0", pth("p/q/r")) == 0);
    CHECK(has(reason(), "No such file"));
    CHECK(!exists(pth("p")));
    CHECK(call("make_directory \"%s\" 1", pth("p/q/r")) == 1);
    CHECK(lstat(pth("p/q/r"), &info) == 0 && S_ISDIR(info.st_mode) != 0);
    CHECK(call("make_directory \"%s\" 1", pth("p/q/r")) == 1);
    CHECK(call("make_directory \"%s\" 1", pth("p//q/s/")) == 1);
    CHECK(exists(pth("p/q/s")));
    CHECK(call("make_directory \"%s\" 0", pth("a.txt")) == 0);
    CHECK(call("make_directory \"%s\" 1", pth("a.txt")) == 0);
    CHECK(has(reason(), "File exists"));
    CHECK(call("make_directory \"%s\" 1", pth("a.txt/x")) == 0);
    CHECK(has(reason(), "Not a directory"));
    CHECK(call("make_directory \"\" 1") == 0);
    CHECK(has(reason(), "no directory name"));
    make_fail("mkdir", 0, EACCES);
    CHECK(call("make_directory \"%s\" 0", pth("denied")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(!exists(pth("denied")));
    make_fail_on("mkdir", "/m2/n", EACCES);
    CHECK(call("make_directory \"%s\" 1", pth("m2/n/o")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(exists(pth("m2")));
    CHECK(!exists(pth("m2/n")));
    make_fail("", 0, 0);

    /* A name which is too long for the program. */
    {
        char longname[PATH_MAX + 10];

        memset(longname, 'x', sizeof longname - 1);
        longname[0] = '/';
        longname[sizeof longname - 1] = '\0';
        CHECK(call("make_directory \"%s\" 1", longname) == 0);
        CHECK(has(reason(), "too long"));
    }
    CHECK(call("delete_file \"%s\" 1", pth("p")) == 1);
    CHECK(call("delete_file \"%s\" 1", pth("m2")) == 1);
    CHECK(call("delete_file \"%s\" 0", pth("new")) == 1);
}


static void
test_chmod(void)
{
    struct stat info;

    CHECK(call("chmod_file \"%s\" 0600", pth("a.txt")) == 1);
    CHECK(lstat(pth("a.txt"), &info) == 0);
    CHECK((info.st_mode & 07777) == 0600);
    CHECK(call("chmod_file \"%s\" 04755", pth("a.txt")) == 1);
    CHECK(lstat(pth("a.txt"), &info) == 0);
    CHECK((info.st_mode & 07777) == 04755);
    CHECK(call("chmod_file \"%s\" 0644", pth("a.txt")) == 1);
    CHECK(call("chmod_file \"%s\" 010000", pth("a.txt")) == 0);
    CHECK(has(reason(), "from 0 to 07777"));
    CHECK(call("chmod_file \"%s\" -1", pth("a.txt")) == 0);
    CHECK(call("chmod_file \"%s\" 0644", pth("missing")) == 0);
    CHECK(has(reason(), "No such file"));
    make_fail("chmod", 0, EPERM);
    CHECK(call("chmod_file \"%s\" 0600", pth("a.txt")) == 0);
    CHECK(has(reason(), "Operation not permitted"));
    make_fail("", 0, 0);
    CHECK(lstat(pth("a.txt"), &info) == 0);
    CHECK((info.st_mode & 07777) == 0644);
}



static void
test_delete(void)
{
    static const char *const refused[] = {
        "/", "", ".", "..", "/.", "/..", "//", "x/..", "x/.", "x/sub/..", "./"
    };
    size_t i;
    char path[PATH_MAX * 3];

    for (i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        char name[PATH_MAX * 3];

        if (refused[i][0] == 'x') {
            snprintf(name, sizeof name, "%s%s", tree, refused[i] + 1);
        } else {
            snprintf(name, sizeof name, "%s", refused[i]);
        }
        CHECK(call("delete_file \"%s\" 1", name) == 0);
        CHECK(has(reason(), "refused"));
        CHECK(call("delete_file \"%s\" 0", name) == 0);
    }
    CHECK(exists(pth("a.txt")));
    CHECK(exists(pth("sub/inner.txt")));

    /* A file, a missing file. */
    put_file(pth("gone"), "x", 0644, 1577836800);
    CHECK(call("delete_file \"%s\" 0", pth("gone")) == 1);
    CHECK(!exists(pth("gone")));
    CHECK(call("delete_file \"%s\" 0", pth("gone")) == 0);
    CHECK(has(reason(), "No such file"));

    /* A directory: empty, not empty, and with flag 1. */
    CHECK(mkdir(pth("empty"), 0755) == 0);
    CHECK(call("delete_file \"%s\" 0", pth("empty")) == 1);
    CHECK(!exists(pth("empty")));
    CHECK(call("delete_file \"%s\" 0", pth("sub")) == 0);
    CHECK(has(reason(), "Directory not empty"));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(mkdir(pth("tree2"), 0755) == 0);
    CHECK(mkdir(pth("tree2/a"), 0755) == 0);
    CHECK(mkdir(pth("tree2/a/b"), 0755) == 0);
    put_file(pth("tree2/a/b/f"), "f", 0444, 1577836800);
    put_file(pth("tree2/g"), "g", 0644, 1577836800);
    CHECK(call("delete_file \"%s/\" 1", pth("tree2")) == 1);
    CHECK(!exists(pth("tree2")));

    /* A link to a directory is removed as a link, with or without a slash
     * after its name, and with the recursive flag; the directory stays. */
    CHECK(symlink("sub", pth("ld")) == 0);
    CHECK(call("delete_file \"%s\" 1", pth("ld")) == 1);
    CHECK(!exists(pth("ld")));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(symlink("sub", pth("ld")) == 0);
    CHECK(call("delete_file \"%s/\" 1", pth("ld")) == 1);
    CHECK(!exists(pth("ld")));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(symlink("sub", pth("ld")) == 0);
    CHECK(call("delete_file \"%s\" 0", pth("ld")) == 1);
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(symlink("nowhere", pth("dangling")) == 0);
    CHECK(call("delete_file \"%s\" 0", pth("dangling")) == 1);
    CHECK(!exists(pth("dangling")));

    /* A link inside a tree which is deleted is not followed. */
    CHECK(mkdir(pth("tree3"), 0755) == 0);
    CHECK(symlink(pth("sub"), pth("tree3/out")) == 0);
    CHECK(symlink("..", pth("tree3/up")) == 0);
    CHECK(call("delete_file \"%s\" 1", pth("tree3")) == 1);
    CHECK(!exists(pth("tree3")));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(exists(pth("a.txt")));

    /* A tree which is too deep is refused, not followed for ever. */
    snprintf(path, sizeof path, "%s", pth("deep"));
    CHECK(mkdir(path, 0755) == 0);
    for (i = 0; i < 70; i++) {
        strcat(path, "/d");
        CHECK(mkdir(path, 0755) == 0);
    }
    CHECK(call("delete_file \"%s\" 1", pth("deep")) == 0);
    CHECK(has(reason(), "too deep"));
    for (i = 70; i > 0; i--) {
        CHECK(rmdir(path) == 0);
        path[strlen(path) - 2] = '\0';
    }
    CHECK(rmdir(path) == 0);

    /* The system calls fail: nothing is lost which should stay. */
    make_fail_on("unlink", "/a.txt", EACCES);
    CHECK(call("delete_file \"%s\" 0", pth("a.txt")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(exists(pth("a.txt")));
    make_fail_on("unlink", "/inner.txt", EACCES);
    CHECK(call("delete_file \"%s\" 1", pth("sub")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(mkdir(pth("e2"), 0755) == 0);
    make_fail_on("rmdir", "/e2", EBUSY);
    CHECK(call("delete_file \"%s\" 0", pth("e2")) == 0);
    CHECK(has(reason(), "busy"));
    make_fail_on("lstat", "/e2", EACCES);
    CHECK(call("delete_file \"%s\" 0", pth("e2")) == 0);
    make_fail_on("opendir", "/e2", EACCES);
    CHECK(call("delete_file \"%s\" 1", pth("e2")) == 0);
    make_fail_on("readdir", "", EIO);
    CHECK(call("delete_file \"%s\" 1", pth("e2")) == 0);
    make_fail("", 0, 0);
    CHECK(call("delete_file \"%s\" 1", pth("e2")) == 1);
}


/* The text, the mode and the type of a copy are those of the source. */
static void
test_copy(void)
{
    struct stat info;
    char target[PATH_MAX];
    char big[1000];
    FILE *file;
    long i;

    /* A file. */
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("c1")) == 1);
    CHECK_TEXT(file_text(pth("c1")), "hello\n");
    CHECK(lstat(pth("c1"), &info) == 0 && (info.st_mode & 07777) == 0644);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("ro.txt"), pth("c2")) == 1);
    CHECK_TEXT(file_text(pth("c2")), "ro\n");
    CHECK(lstat(pth("c2"), &info) == 0 && (info.st_mode & 07777) == 0444);

    /* A target which exists is an error without the flag, and is replaced
     * with it; the same file is refused; a directory is not replaced. */
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("b.c"), pth("c1")) == 0);
    CHECK(has(reason(), "the file exists"));
    CHECK_TEXT(file_text(pth("c1")), "hello\n");
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("ro.txt"), pth("c1")) == 1);
    CHECK_TEXT(file_text(pth("c1")), "ro\n");
    CHECK(lstat(pth("c1"), &info) == 0 && (info.st_mode & 07777) == 0444);
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("a.txt"), pth("a.txt")) == 0);
    CHECK(has(reason(), "same file"));
    CHECK_TEXT(file_text(pth("a.txt")), "hello\n");
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("a.txt"), pth("sub")) == 0);
    CHECK(has(reason(), "is a directory"));
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("missing"), pth("c3")) == 0);
    CHECK(has(reason(), "No such file"));
    CHECK(!exists(pth("c3")));
    CHECK(call("copy_file \"\" \"x\" 0") == 0);
    CHECK(has(reason(), "no file name"));

    /* A target which is a link is replaced, never written through. */
    CHECK(symlink("a.txt", pth("alias")) == 0);
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("ro.txt"), pth("alias")) == 1);
    CHECK_TEXT(file_text(pth("a.txt")), "hello\n");
    CHECK_TEXT(file_text(pth("alias")), "ro\n");
    CHECK(lstat(pth("alias"), &info) == 0 && S_ISREG(info.st_mode) != 0);
    CHECK(unlink(pth("alias")) == 0);

    /* A file of more than one block. */
    file = fopen(pth("large"), "wb");
    CHECK(file != NULL);
    memset(big, 'z', sizeof big);
    for (i = 0; i < 200; i++) {
        CHECK(fwrite(big, 1, sizeof big, file) == sizeof big);
    }
    CHECK(fclose(file) == 0);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("large"), pth("large2")) == 1);
    CHECK(lstat(pth("large2"), &info) == 0 && info.st_size == 200000);

    /* A directory needs flag 2. */
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("sub"), pth("sub2")) == 0);
    CHECK(has(reason(), "is a directory"));
    CHECK(!exists(pth("sub2")));
    CHECK(symlink("inner.txt", pth("sub/inlink")) == 0);
    CHECK(symlink("..", pth("sub/up")) == 0);
    CHECK(symlink(".", pth("sub/self")) == 0);
    CHECK(mkdir(pth("sub/ro"), 0755) == 0);
    CHECK(chmod(pth("sub/ro"), 0755) == 0);
    put_file(pth("sub/ro/f"), "f", 0444, 1577836800);
    CHECK(chmod(pth("sub/ro"), 0555) == 0);
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("sub"), pth("sub2")) == 1);
    CHECK_TEXT(file_text(pth("sub2/inner.txt")), "inner\n");
    CHECK_TEXT(file_text(pth("sub2/ro/f")), "f");
    CHECK(lstat(pth("sub2/ro"), &info) == 0 && (info.st_mode & 07777) == 0555);
    CHECK(lstat(pth("sub2/inlink"), &info) == 0 && S_ISLNK(info.st_mode) != 0);
    CHECK(readlink(pth("sub2/up"), target, sizeof target) == 2);
    CHECK(lstat(pth("sub2/self"), &info) == 0 && S_ISLNK(info.st_mode) != 0);
    CHECK(lstat(pth("sub2"), &info) == 0 && (info.st_mode & 07777) == 0755);

    /* A directory without write permission cannot be changed, so the next
     * steps work with the directories which can be. */
    CHECK(chmod(pth("sub/ro"), 0755) == 0);
    CHECK(chmod(pth("sub2/ro"), 0755) == 0);

    /* An existing directory needs flag 1 as well, and is then merged. */
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("sub"), pth("sub2")) == 0);
    CHECK(has(reason(), "the file exists"));
    CHECK(call("copy_file \"%s\" \"%s\" 3", pth("sub"), pth("sub2")) == 1);
    CHECK(call("copy_file \"%s\" \"%s\" 3", pth("a.txt"), pth("sub2")) == 0);
    CHECK(has(reason(), "is a directory"));
    CHECK(call("copy_file \"%s\" \"%s\" 3", pth("sub"), pth("a.txt")) == 0);

    /* A tree copied into itself does not copy the copy. */
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("sub"), pth("sub/again")) == 1);
    CHECK_TEXT(file_text(pth("sub/again/inner.txt")), "inner\n");
    CHECK(!exists(pth("sub/again/again")));
    CHECK(call("delete_file \"%s\" 1", pth("sub/again")) == 1);

    /* A pipe is not copied. */
    CHECK(mkfifo(pth("pipe"), 0644) == 0);
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("pipe"), pth("pipe2")) == 0);
    CHECK(has(reason(), "not a regular file"));
    CHECK(unlink(pth("pipe")) == 0);

    /* A link is copied as a link. */
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("link"), pth("link2")) == 1);
    CHECK(lstat(pth("link2"), &info) == 0 && S_ISLNK(info.st_mode) != 0);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("link"), pth("link2")) == 0);
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("link"), pth("sub")) == 0);
    CHECK(has(reason(), "the file exists"));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(call("copy_file \"%s\" \"%s\" 1", pth("ro.txt"), pth("link2")) == 1);
    CHECK_TEXT(file_text(pth("link2")), "ro\n");

    /* The system calls fail; a half made file is removed. */
    make_fail_on("open", "/a.txt", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f1")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(!exists(pth("f1")));
    make_fail_on("open", "/f2", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f2")) == 0);
    CHECK(!exists(pth("f2")));
    make_fail("read", 0, EIO);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f3")) == 0);
    CHECK(has(reason(), "Input/output error"));
    CHECK(!exists(pth("f3")));
    make_fail("write", 0, ENOSPC);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f4")) == 0);
    CHECK(has(reason(), "No space left"));
    CHECK(!exists(pth("f4")));
    make_fail("write", 1, EIO);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("large"), pth("f5")) == 0);
    CHECK(!exists(pth("f5")));
    make_fail("close", 1, EIO);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f6")) == 0);
    CHECK(!exists(pth("f6")));
    make_fail_on("chmod", "/f7", EPERM);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f7")) == 0);
    CHECK(has(reason(), "Operation not permitted"));
    CHECK(!exists(pth("f7")));
    make_fail_on("mkdir", "/f8", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("sub"), pth("f8")) == 0);
    CHECK(!exists(pth("f8")));
    make_fail_on("readlink", "/link", EIO);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("link"), pth("f9")) == 0);
    CHECK(!exists(pth("f9")));
    make_fail_on("symlink", "/f10", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("link"), pth("f10")) == 0);
    make_fail_on("opendir", "/sub", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("sub"), pth("f11")) == 0);
    CHECK(!exists(pth("f11")));
    make_fail_on("lstat", "/a.txt", EACCES);
    CHECK(call("copy_file \"%s\" \"%s\" 0", pth("a.txt"), pth("f12")) == 0);
    make_fail("", 0, 0);

    /* A tree which is too deep is refused. */
    snprintf(target, sizeof target, "%s", pth("deep"));
    CHECK(mkdir(target, 0755) == 0);
    for (i = 0; i < 70; i++) {
        strcat(target, "/d");
        CHECK(mkdir(target, 0755) == 0);
    }
    CHECK(call("copy_file \"%s\" \"%s\" 2", pth("deep"), pth("deep2")) == 0);
    CHECK(has(reason(), "too deep"));
    CHECK(!exists(pth("deep2")));
    for (i = 70; i > 0; i--) {
        CHECK(rmdir(target) == 0);
        target[strlen(target) - 2] = '\0';
    }
    CHECK(rmdir(target) == 0);
    CHECK(chmod(pth("sub/ro"), 0755) == 0);
    CHECK(chmod(pth("sub2/ro"), 0755) == 0);
    CHECK(call("delete_file \"%s\" 1", pth("sub2")) == 1);
    CHECK(call("delete_file \"%s\" 1", pth("sub/ro")) == 1);
    CHECK(unlink(pth("sub/inlink")) == 0);
    CHECK(unlink(pth("sub/up")) == 0);
    CHECK(unlink(pth("sub/self")) == 0);
    CHECK(unlink(pth("c1")) == 0);
    CHECK(unlink(pth("c2")) == 0);
    CHECK(unlink(pth("large")) == 0);
    CHECK(unlink(pth("large2")) == 0);
    CHECK(unlink(pth("link2")) == 0);
}


static void
test_rename(void)
{
    char text[PATH_MAX];

    /* A file, a directory, a link. */
    CHECK(call("rename_file \"%s\" \"%s\"", pth("b.c"), pth("b2.c")) == 1);
    CHECK(!exists(pth("b.c")) && exists(pth("b2.c")));
    CHECK(call("rename_file \"%s\" \"%s\"", pth("b2.c"), pth("b.c")) == 1);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("link"), pth("link3")) == 1);
    CHECK(readlink(pth("link3"), text, sizeof text) == 5);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("link3"), pth("link")) == 1);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub"), pth("sub3")) == 1);
    CHECK(exists(pth("sub3/inner.txt")));
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub3"), pth("sub")) == 1);

    /* Nothing is replaced. */
    CHECK(call("rename_file \"%s\" \"%s\"", pth("a.txt"), pth("ro.txt")) == 0);
    CHECK(has(reason(), "the file exists"));
    CHECK_TEXT(file_text(pth("a.txt")), "hello\n");
    CHECK_TEXT(file_text(pth("ro.txt")), "ro\n");
    CHECK(call("rename_file \"%s\" \"%s\"", pth("missing"), pth("m")) == 0);
    CHECK(has(reason(), "No such file"));
    CHECK(call("rename_file \"%s\" \"%s\"", pth("a.txt"), pth("nodir/x")) == 0);
    CHECK(has(reason(), "No such file"));
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub"), pth("sub/in")) == 0);
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(call("rename_file \"\" \"x\"") == 0);
    CHECK(call("rename_file \"%s/..\" \"%s\"", tree, pth("up")) == 0);
    CHECK(has(reason(), "refused"));
    CHECK(call("rename_file \"/\" \"%s\"", pth("root")) == 0);

    /* The system call fails. */
    make_fail("rename", 0, EACCES);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("a.txt"), pth("a2")) == 0);
    CHECK(has(reason(), "Permission denied"));
    CHECK(exists(pth("a.txt")) && !exists(pth("a2")));

    /* Between two file systems: copy, then delete. */
    make_fail("rename", 0, EXDEV);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("a.txt"), pth("a2")) == 1);
    CHECK(!exists(pth("a.txt")));
    CHECK_TEXT(file_text(pth("a2")), "hello\n");
    make_fail("rename", 0, EXDEV);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("a2"), pth("a.txt")) == 1);
    make_fail("rename", 0, EXDEV);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub"), pth("sub4")) == 1);
    CHECK(!exists(pth("sub")));
    CHECK_TEXT(file_text(pth("sub4/inner.txt")), "inner\n");
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub4"), pth("sub")) == 1);

    /* A copy which fails leaves the source and removes the half copy. */
    make_fail_on("rename", "/sub", EXDEV);
    add_fail_on("open", "/inner.txt", EIO);
    CHECK(call("rename_file \"%s\" \"%s\"", pth("sub"), pth("sub5")) == 0);
    CHECK(has(reason(), "Input/output error"));
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(!exists(pth("sub5")));
    make_fail("", 0, 0);
}



/* The text of the line "n" of the buffer (from 1), in a static copy. */
static const char *
line_text(int64_t n)
{
    static char copy[4][2048];
    static int next;
    const char *text = text_now();
    char *out = copy[next];
    size_t length;

    next = (next + 1) % 4;
    while (n > 1 && text[0] != '\0') {
        const char *end = strchr(text, '\n');

        if (end == NULL) {
            text += strlen(text);
            break;
        }
        text = end + 1;
        n--;
    }
    length = strcspn(text, "\n");
    if (length >= sizeof copy[0]) {
        length = sizeof copy[0] - 1;
    }
    memcpy(out, text, length);
    out[length] = '\0';

    return out;
}


static int
line_count(void)
{
    const char *text = text_now();
    int count = 0;

    while (text[0] != '\0') {
        const char *end = strchr(text, '\n');

        count++;
        if (end == NULL) {
            break;
        }
        text = end + 1;
    }

    return count;
}


/* The names of the entries (the text of the lines from line 2 on, from the
 * column "from"), joined with a bar.  The entry "..", which is on line 2 of
 * every directory but the root, is left out. */
static const char *
names_from(size_t from)
{
    static char joined[600000];
    int count = line_count();
    int i;

    joined[0] = '\0';
    for (i = 3; i <= count; i++) {
        const char *line = line_text(i);

        if (i > 3) {
            strcat(joined, "|");
        }
        if (from <= strlen(line) + 1) {
            strcat(joined, line + from - 1);
        }
    }

    return joined;
}


/* The column (from 1) where the names start: after the first time of day,
 * which is the only text with a colon before the name. */
static size_t
name_column(void)
{
    const char *line = line_text(2);

    if (line_count() < 2 || strchr(line, ':') == NULL) {
        return 1;
    }

    return strcspn(line, ":") + 5;
}


/* The names of the entries (what follows the time on each line). */
static const char *
names(void)
{
    return names_from(name_column());
}


/* Start again with the known tree and a new dired buffer on it. */
static void
fresh(void)
{
    call("th::kill_dired \"%s\"", tree);
    tmp_remove_tree(tree);
    make_tree();
    script_reset(&script);
    answer(tree);
    run("dired::open", NULL);
}


static void
test_layout(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    CHECK(value_of("th::named \"dired: x\"") == 0);
    snprintf(expect, sizeof expect, "dired: %s", tree);
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK(value_of("th::read_only") == 1);
    CHECK(line_count() == 8);
    snprintf(expect, sizeof expect, "%s  total 6, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);
    CHECK_TEXT(line_text(2) + 42, "../");
    CHECK(strncmp(line_text(2), "  d", 3) == 0);
    CHECK_TEXT(line_text(3), "  -rw------- tester    1 2020-02-02 02:02 "
               ".hidden");
    CHECK_TEXT(line_text(4), "  -rw-r--r-- tester    6 2020-01-02 03:04 "
               "a.txt");
    CHECK_TEXT(line_text(5), "  -rw-r--r-- tester    0 2020-01-01 00:00 b.c");
    CHECK_TEXT(line_text(6), "  lrwxrwxrwx tester    5 2020-01-26 00:53 "
               "link -> a.txt");
    CHECK_TEXT(line_text(7), "  -r--r--r-- tester    3 2020-03-05 06:07 "
               "ro.txt");
    CHECK_TEXT(line_text(8), "  drwxr-xr-x tester 4096 2020-01-03 00:00 sub/");
    CHECK(line_now() == 3);
    CHECK(column_now() == 43);
}


/* A key map of a buffer. */
static void
test_buffer_keyboard(void)
{
    int64_t map;

    fresh();
    CHECK(value_of("inq_buffer_keyboard") != 0);
    run("set_buffer_keyboard 0", NULL);
    CHECK(value_of("inq_buffer_keyboard") == 0);
    map = value_of("new_keyboard");
    CHECK(map > 1);
    CHECK(call("set_buffer_keyboard %" PRId64, map) == 0);
    CHECK(call("inq_buffer_keyboard") == map);
    CHECK(call("set_buffer_keyboard 0") == map);
    CHECK(fails_with("set_buffer_keyboard 999", "no such keyboard"));
    CHECK(fails_with("set_buffer_keyboard -1", "no such keyboard"));
    CHECK(value_of("inq_buffer_keyboard") == 0);
    run("keyboard_pop 1", NULL);
}



/* The marks and the moves. */
static void
test_marks_and_moves(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    press("p");
    CHECK(line_now() == 2);
    press("n");
    CHECK(line_now() == 3);
    press("n");
    CHECK(line_now() == 4);
    CHECK(column_now() == 43);
    send("Down", "");
    CHECK(line_now() == 5);
    send("Up", "");
    CHECK(line_now() == 4);
    press("nnnnnnnnnn");
    CHECK(line_now() == 8);
    send("Down", "");
    CHECK(line_now() == 8);
    press("pppppppppppp");
    CHECK(line_now() == 2);
    send("Up", "");
    CHECK(line_now() == 2);
    press("n");

    /* m marks and goes down, u unmarks and goes down, d flags. */
    press("n");
    press("m");
    CHECK(line_now() == 5);
    CHECK(line_text(4)[0] == '*');
    snprintf(expect, sizeof expect, "%s  total 6, 1 marked", tree);
    CHECK_TEXT(line_text(1), expect);
    press("d");
    CHECK(line_now() == 6);
    CHECK(line_text(5)[0] == 'D');
    snprintf(expect, sizeof expect, "%s  total 6, 1 marked, 1 to delete",
             tree);
    CHECK_TEXT(line_text(1), expect);
    CHECK(line_text(6)[0] == ' ');
    press("pp");
    CHECK(line_now() == 4);
    press("u");
    CHECK(line_text(4)[0] == ' ');
    CHECK(line_now() == 5);
    snprintf(expect, sizeof expect, "%s  total 6, 0 marked, 1 to delete",
             tree);
    CHECK_TEXT(line_text(1), expect);
    press("m");
    press("U");
    CHECK(line_text(5)[0] == ' ');
    CHECK(line_text(6)[0] == ' ');
    snprintf(expect, sizeof expect, "%s  total 6, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);
    CHECK_TEXT(last_message(), "All marks removed.");

    /* The last entry: a mark there stays on the line. */
    press("nnnnnnn");
    CHECK(line_now() == 8);
    press("m");
    CHECK(line_now() == 8);
    CHECK(line_text(8)[0] == '*');

    /* On the first line there is no file. */
    send("Up", "");
    press("U");
    run("move_abs 1 1", NULL);
    press("m");
    CHECK_TEXT(last_message(), "There is no file on this line.");
    CHECK(line_text(1)[0] != '*');
}


/* Marks stay when the directory is drawn again. */
static void
test_marks_stay(void)
{
    FILE *file;

    fresh();
    press("nm");
    press("nd");
    file = fopen(pth("0new"), "wb");
    CHECK(file != NULL);
    CHECK(fclose(file) == 0);
    press("g");
    CHECK_TEXT(last_message(), "Refreshed.");
    CHECK_TEXT(names(), ".hidden|0new|a.txt|b.c|link -> a.txt|ro.txt|sub/");
    CHECK(line_text(4)[0] == ' ');
    CHECK(line_text(5)[0] == '*');
    CHECK(line_text(6)[0] == ' ');
    CHECK(line_text(7)[0] == 'D' || line_text(6)[0] == 'D');
    CHECK(unlink(pth("0new")) == 0);
}


/* g keeps the cursor on the name, not on the line. */
static void
test_refresh_keeps_name(void)
{
    FILE *file;

    fresh();
    press("nn");
    CHECK(line_now() == 5);
    file = fopen(pth("0new"), "wb");
    CHECK(file != NULL);
    CHECK(fclose(file) == 0);
    press("g");
    CHECK(line_now() == 6);
    CHECK(column_now() == 43);
    CHECK(unlink(pth("0new")) == 0);
    press("g");
    CHECK(line_now() == 5);
    CHECK(unlink(pth("b.c")) == 0);
    press("g");
    CHECK_TEXT(names(), ".hidden|a.txt|link -> a.txt|ro.txt|sub/");
    CHECK(line_now() == 5);
    put_file(pth("b.c"), "", 0644, 1577836800);
}


/* The sorts, directories first, hidden names. */
static void
test_sorts(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    press("s");
    CHECK_TEXT(last_message(), "Sorted by time.");
    CHECK_TEXT(names(), "ro.txt|.hidden|link -> a.txt|sub/|a.txt|b.c");
    snprintf(expect, sizeof expect, "%s  total 6, 0 marked  [sort: time]",
             tree);
    CHECK_TEXT(line_text(1), expect);
    CHECK(line_now() == 4);
    press("s");
    CHECK_TEXT(last_message(), "Sorted by size.");
    CHECK_TEXT(names(), "sub/|a.txt|link -> a.txt|ro.txt|.hidden|b.c");
    press("s");
    CHECK_TEXT(last_message(), "Sorted by extension.");
    CHECK_TEXT(names(), ".hidden|link -> a.txt|sub/|b.c|a.txt|ro.txt");
    press("s");
    CHECK_TEXT(last_message(), "Sorted by name.");
    CHECK_TEXT(names(), ".hidden|a.txt|b.c|link -> a.txt|ro.txt|sub/");
    snprintf(expect, sizeof expect, "%s  total 6, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);

    /* The cursor stays on its name when the order changes. */
    press("nnnnn");
    CHECK_TEXT(line_text(line_now()) + 42, "sub/");
    press("s");
    CHECK_TEXT(line_text(line_now()) + 42, "sub/");

    press("sss");
    press("F");
    CHECK_TEXT(last_message(), "Directories first.");
    CHECK_TEXT(names(), "sub/|.hidden|a.txt|b.c|link -> a.txt|ro.txt");
    press("F");
    CHECK_TEXT(last_message(), "Directories sorted with the files.");
    CHECK_TEXT(names(), ".hidden|a.txt|b.c|link -> a.txt|ro.txt|sub/");
    press(".");
    CHECK_TEXT(last_message(), "Names with a dot hidden.");
    CHECK_TEXT(names(), "a.txt|b.c|link -> a.txt|ro.txt|sub/");
    snprintf(expect, sizeof expect, "%s  total 5, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);
    press(".");
    CHECK_TEXT(last_message(), "Names with a dot shown.");
    CHECK_TEXT(names(), ".hidden|a.txt|b.c|link -> a.txt|ro.txt|sub/");
}


/* Narrowing and marking by a pattern. */
static void
test_patterns(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    answer("*.txt");
    press("a");
    CHECK_TEXT(names(), "a.txt|ro.txt");
    CHECK_TEXT(last_message(), "2 files shown.");
    snprintf(expect, sizeof expect,
             "%s  total 2, 0 marked  [narrow: *.txt]", tree);
    CHECK_TEXT(line_text(1), expect);
    CHECK(line_count() == 4);
    answer("");
    press("a");
    CHECK_TEXT(names(), ".hidden|a.txt|b.c|link -> a.txt|ro.txt|sub/");
    CHECK_TEXT(last_message(), "All names shown.");
    answer("su");
    press("a");
    CHECK_TEXT(names(), "sub/");
    answer("nothing like this");
    press("a");
    CHECK(line_count() == 2);
    CHECK_TEXT(line_text(2) + name_column() - 1, "../");
    press("nnpp");
    answer("");
    press("a");
    CHECK(line_count() == 8);

    answer("*.c");
    press("%m");
    CHECK_TEXT(last_message(), "1 file marked.");
    CHECK(line_text(5)[0] == '*');
    answer("txt");
    press("%m");
    CHECK_TEXT(last_message(), "2 files marked.");
    CHECK(line_text(4)[0] == '*');
    CHECK(line_text(7)[0] == '*');
    snprintf(expect, sizeof expect, "%s  total 6, 3 marked", tree);
    CHECK_TEXT(line_text(1), expect);

    /* A marked name which a pattern hides is not marked any more. */
    answer("b.");
    press("a");
    CHECK_TEXT(names(), "b.c");
    CHECK(line_text(3)[0] == '*');
    answer("");
    press("a");
    CHECK(line_text(4)[0] == ' ');

    /* Esc cancels a question. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("a");
    CHECK_TEXT(last_message(), "Cancelled.");
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("%m");
    CHECK_TEXT(last_message(), "Cancelled.");
}


/* Typing in the buffer does not change it: every key is a command. */
static void
test_read_only(void)
{
    char before[8192];
    const char *keys = "abcdefghijklmnopqrstuvwxyz0123456789 !@#$&*()-=[]";
    size_t i;

    fresh();
    snprintf(before, sizeof before, "%s", text_now());
    CHECK(value_of("th::read_only") == 1);
    for (i = 0; keys[i] != '\0'; i++) {
        char one[2];

        /* Keys which are commands of dired are left out: they may change
         * the files or the display, and have tests of their own. */
        if (strchr("fovmudUxRC+MgsanpqF.^%", keys[i]) != NULL) {
            continue;
        }
        one[0] = keys[i];
        one[1] = '\0';
        script_reset(&script);
        if (keys[i] == ' ') {
            send("space", " ");
        } else {
            send(one, one);
        }
        CHECK(strcmp(text_now(), before) == 0);
    }
    send("Backspace", "\b");
    send("Delete", "");
    send("Tab", "\t");
    CHECK(strcmp(text_now(), before) == 0);
    CHECK_TEXT(last_message(), "Buffer is read only.");
    CHECK(value_of("th::read_only") == 1);
    press("z");
    CHECK_TEXT(last_message(), "Buffer is read only.");
}



/* Put the cursor on an entry by its name (the text at the name column). */
static void
goto_name(const char *name)
{
    int count = line_count();
    int i;
    size_t from = name_column();

    for (i = 2; i <= count; i++) {
        const char *line = line_text(i);

        if (from <= strlen(line) + 1 &&
            (strcmp(line + from - 1, name) == 0 ||
             (strncmp(line + from - 1, name, strlen(name)) == 0 &&
              strcmp(line + from - 1 + strlen(name), "/") == 0))) {
            while (line_now() < i) {
                press("n");
            }
            while (line_now() > i) {
                press("p");
            }

            return;
        }
    }
    printf("FAILED: no entry %s in the buffer\n", name);
    failures++;
}


/* Deleting. */
static void
test_execute(void)
{
    char expect[PATH_MAX * 3];
    const char *two[2];

    fresh();

    /* Nothing is marked. */
    press("x");
    CHECK_TEXT(last_message(), "No files are marked for deletion.");

    /* The answer n deletes nothing. */
    goto_name("a.txt");
    press("d");
    goto_name("b.c");
    press("d");
    answer_key("n");
    press("x");
    CHECK_TEXT(last_message(), "Nothing deleted.");
    CHECK(exists(pth("a.txt")) && exists(pth("b.c")));
    CHECK(line_text(4)[0] == 'D' && line_text(5)[0] == 'D');

    /* The answer y does. */
    answer_key("y");
    press("x");
    CHECK_TEXT(last_message(), "Deleted 2 files.");
    CHECK(!exists(pth("a.txt")) && !exists(pth("b.c")));
    CHECK_TEXT(names(), ".hidden|link -> a.txt|ro.txt|sub/");
    snprintf(expect, sizeof expect, "%s  total 4, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);

    /* A link is deleted as a link; its target is gone already here, so make
     * a new one and see that the file stays. */
    put_file(pth("a.txt"), "hello\n", 0644, 1577934240);
    press("g");
    goto_name("link -> a.txt");
    press("d");
    answer_key("y");
    press("x");
    CHECK_TEXT(last_message(), "Deleted 1 file.");
    CHECK(!exists(pth("link")) && exists(pth("a.txt")));

    /* A directory: a second question for it, and n keeps it. */
    goto_name("sub/");
    press("d");
    two[0] = "y";
    two[1] = "n";
    answers(two, 2);
    press("x");
    CHECK_TEXT(last_message(), "Deleted 0 files.  1 skipped.");
    CHECK(exists(pth("sub/inner.txt")));
    CHECK(line_text(line_now())[0] == 'D' ||
          line_text(line_now() - 1)[0] == 'D');
    two[1] = "y";
    answers(two, 2);
    press("x");
    CHECK_TEXT(last_message(), "Deleted 1 file.");
    CHECK(!exists(pth("sub")));

    /* One of the files fails: the others are still deleted, and the message
     * says which one and why. */
    put_file(pth("f1"), "1", 0644, 1577836800);
    put_file(pth("f2"), "2", 0644, 1577836800);
    put_file(pth("f3"), "3", 0644, 1577836800);
    press("g");
    goto_name("f1");
    press("d");
    press("d");
    press("d");
    make_fail_on("unlink", "/f2", EACCES);
    answer_key("y");
    press("x");
    snprintf(expect, sizeof expect, "2 done, 1 failed: %s/f2: Permission "
             "denied", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(!exists(pth("f1")) && exists(pth("f2")) && !exists(pth("f3")));
    CHECK(line_text(line_now())[0] == 'D' ||
          line_text(line_now() - 1)[0] == 'D');
    make_fail("", 0, 0);
    answer_key("y");
    press("x");
    CHECK(!exists(pth("f2")));

    /* A directory which cannot be deleted. */
    CHECK(mkdir(pth("dd"), 0755) == 0);
    put_file(pth("dd/x"), "x", 0644, 1577836800);
    press("g");
    goto_name("dd/");
    press("d");
    make_fail_on("unlink", "/dd/x", EACCES);
    two[0] = "y";
    two[1] = "y";
    answers(two, 2);
    press("x");
    CHECK(has(last_message(), "0 done, 1 failed:"));
    CHECK(exists(pth("dd/x")));
    make_fail("", 0, 0);

    /* Esc is no. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("x");
    CHECK_TEXT(last_message(), "Nothing deleted.");
    CHECK(exists(pth("dd/x")));

    /* The question names the files when there are few. */
    CHECK_TEXT(scall("dired::delete_question 1 \"a\""),
               "Delete 1 file (a)?");
    CHECK_TEXT(scall("dired::delete_question 3 \"a, b, c\""),
               "Delete 3 files (a, b, c)?");
    CHECK_TEXT(scall("dired::delete_question 4 \"a, b, c, d\""),
               "Delete 4 files?");
}


/* Renaming and moving. */
static void
test_rename_keys(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    goto_name("a.txt");
    answer("z.txt");
    press("R");
    CHECK_TEXT(last_message(), "Renamed 1 file.");
    CHECK(!exists(pth("a.txt")) && exists(pth("z.txt")));
    CHECK_TEXT(file_text(pth("z.txt")), "hello\n");
    CHECK(line_text(line_now())[name_column() - 1] == 'z');

    /* The prompt starts with the old name: appending to it works. */
    script_reset(&script);
    script_type(&script, "2");
    script_key(&script, "Enter", "\r", 0);
    press("R");
    CHECK(exists(pth("z.txt2")));
    CHECK(!exists(pth("z.txt")));
    answer("z.txt");
    press("R");
    CHECK(exists(pth("z.txt")));

    /* A name which exists is a failure, and nothing is lost. */
    answer("ro.txt");
    press("R");
    snprintf(expect, sizeof expect, "0 done, 1 failed: %s/ro.txt: the file "
             "exists", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(exists(pth("z.txt")) && exists(pth("ro.txt")));

    /* Esc and an empty answer cancel. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("R");
    CHECK_TEXT(last_message(), "Cancelled.");
    answer("");
    press("R");
    CHECK_TEXT(last_message(), "Cancelled.");
    CHECK(exists(pth("z.txt")));

    /* A directory takes the file into itself. */
    answer("sub");
    press("R");
    CHECK(!exists(pth("z.txt")) && exists(pth("sub/z.txt")));
    CHECK_TEXT(last_message(), "Renamed 1 file.");

    /* A name with a directory part, and with ".." */
    goto_name("b.c");
    answer("sub/../sub/b2.c");
    press("R");
    CHECK(exists(pth("sub/b2.c")) && !exists(pth("b.c")));
    answer("a/b");
    goto_name("ro.txt");
    press("R");
    CHECK(has(last_message(), "0 done, 1 failed:"));
    CHECK(exists(pth("ro.txt")));

    /* Several marked files go into a directory; a target which is no
     * directory is refused. */
    put_file(pth("m1"), "1", 0644, 1577836800);
    put_file(pth("m2"), "2", 0644, 1577836800);
    press("g");
    goto_name("m1");
    press("m");
    press("m");
    answer("nowhere");
    press("R");
    snprintf(expect, sizeof expect, "%s/nowhere is not a directory.", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(exists(pth("m1")) && exists(pth("m2")));
    answer("sub");
    press("R");
    CHECK_TEXT(last_message(), "Renamed 2 files.");
    CHECK(!exists(pth("m1")) && exists(pth("sub/m1")) &&
          exists(pth("sub/m2")));
    CHECK_TEXT(names(), ".hidden|link -> a.txt|ro.txt|sub/");

    /* A failure of one file does not stop the others. */
    put_file(pth("n1"), "1", 0644, 1577836800);
    put_file(pth("n2"), "2", 0644, 1577836800);
    put_file(pth("n3"), "3", 0644, 1577836800);
    press("g");
    goto_name("n1");
    press("m");
    press("m");
    press("m");
    make_fail_on("rename", "/n2", EACCES);
    answer("sub");
    press("R");
    snprintf(expect, sizeof expect, "2 done, 1 failed: %s/n2: Permission "
             "denied", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(exists(pth("n2")) && exists(pth("sub/n1")) && exists(pth("sub/n3")));
    make_fail("", 0, 0);
}


/* Copying. */
static void
test_copy_keys(void)
{
    const char *list[2];
    char expect[PATH_MAX * 3];

    fresh();
    goto_name("a.txt");
    answer("a2.txt");
    press("C");
    CHECK_TEXT(last_message(), "Copied 1 file.");
    CHECK_TEXT(file_text(pth("a2.txt")), "hello\n");
    CHECK(exists(pth("a.txt")));
    CHECK(line_text(line_now())[name_column() - 1] == 'a');
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "a2.txt");

    /* A target which exists asks first. */
    goto_name("a.txt");
    list[0] = "ro.txt";
    list[1] = "n";
    answers(list, 2);
    press("C");
    CHECK_TEXT(last_message(), "Copied 0 files.  1 skipped.");
    CHECK_TEXT(file_text(pth("ro.txt")), "ro\n");
    list[1] = "y";
    answers(list, 2);
    press("C");
    CHECK_TEXT(last_message(), "Copied 1 file.");
    CHECK_TEXT(file_text(pth("ro.txt")), "hello\n");

    /* A directory is copied with what is in it. */
    goto_name("sub/");
    answer("sub2");
    press("C");
    CHECK_TEXT(file_text(pth("sub2/inner.txt")), "inner\n");
    CHECK(exists(pth("sub/inner.txt")));

    /* Several marked files into a directory. */
    goto_name("a.txt");
    press("m");
    press("m");
    answer("sub");
    press("C");
    CHECK_TEXT(last_message(), "Copied 2 files.");
    CHECK_TEXT(file_text(pth("sub/a.txt")), "hello\n");
    CHECK_TEXT(file_text(pth("sub/a2.txt")), "hello\n");
    press("U");
    answer("sub2/inner.txt");
    goto_name("a.txt");
    press("C");
    CHECK_TEXT(last_message(), "Copied 0 files.  1 skipped.");

    /* A failure is reported with its reason. */
    goto_name("b.c");
    make_fail_on("open", "/b3.c", EACCES);
    answer("b3.c");
    press("C");
    snprintf(expect, sizeof expect, "0 done, 1 failed: %s/b3.c: Permission "
             "denied", tree);
    CHECK_TEXT(last_message(), expect);
    make_fail("", 0, 0);

    /* Esc cancels. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("C");
    CHECK_TEXT(last_message(), "Cancelled.");
}


/* Making directories and changing modes. */
static void
test_mkdir_and_mode(void)
{
    struct stat info;
    char expect[PATH_MAX * 3];

    fresh();
    answer("made");
    press("+");
    snprintf(expect, sizeof expect, "Made the directory %s/made.", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(lstat(pth("made"), &info) == 0 && S_ISDIR(info.st_mode) != 0);
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "made/");
    answer("p/q/r");
    press("+");
    CHECK(exists(pth("p/q/r")));
    answer("made");
    press("+");
    CHECK(has(last_message(), "made already exists."));
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("+");
    CHECK_TEXT(last_message(), "Cancelled.");

    /* The mode of the file on the line, then of the marked files. */
    goto_name("a.txt");
    answer("600");
    press("M");
    CHECK_TEXT(last_message(), "Changed the mode of 1 file.");
    CHECK(lstat(pth("a.txt"), &info) == 0 && (info.st_mode & 07777) == 0600);
    CHECK(has(line_text(line_now()), "-rw-------"));
    goto_name("b.c");
    press("m");
    press("m");
    answer("0640");
    press("M");
    CHECK_TEXT(last_message(), "Changed the mode of 2 files.");
    CHECK(lstat(pth("b.c"), &info) == 0 && (info.st_mode & 07777) == 0640);
    CHECK(lstat(pth("link"), &info) == 0);
    press("U");
    answer("9");
    press("M");
    CHECK(has(last_message(), "is not an octal mode"));
    answer("12345");
    press("M");
    CHECK(has(last_message(), "is not an octal mode"));
    answer("");
    press("M");
    CHECK(has(last_message(), "is not an octal mode"));
    CHECK(lstat(pth("b.c"), &info) == 0 && (info.st_mode & 07777) == 0640);
    goto_name("a.txt");
    make_fail_on("chmod", "/a.txt", EPERM);
    answer("644");
    press("M");
    snprintf(expect, sizeof expect, "0 done, 1 failed: %s/a.txt: Operation "
             "not permitted", tree);
    CHECK_TEXT(last_message(), expect);
    make_fail("", 0, 0);
}


/* Going up, opening, viewing, closing. */
static void
test_open_keys(void)
{
    char expect[PATH_MAX * 3];
    int64_t buffers;

    fresh();

    /* Enter on a directory opens another dired in the same window. */
    goto_name("sub/");
    send("Enter", "\r");
    snprintf(expect, sizeof expect, "dired: %s/sub", tree);
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK(value_of("th::windows") == 1);
    CHECK(has(names(), "inner.txt"));
    snprintf(expect, sizeof expect, "%s/sub  total 1, 0 marked", tree);
    CHECK_TEXT(line_text(1), expect);

    /* ^ goes up, with the cursor on the directory we came from, and the
     * message of an earlier command does not stay. */
    run("message \"Block deleted.\"", NULL);
    press("^");
    snprintf(expect, sizeof expect, "Directory %s.", tree);
    CHECK_TEXT(last_message(), expect);
    snprintf(expect, sizeof expect, "dired: %s", tree);
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "sub/");

    /* The directory of the buffer is shown again, not another buffer. */
    buffers = value_of("th::buffers");
    goto_name("sub/");
    press("f");
    press("^");
    CHECK(value_of("th::buffers") == buffers);

    /* Enter and f open a file in the same window. */
    goto_name("a.txt");
    send("Enter", "\r");
    CHECK(call("th::named \"a.txt\"") == 1);
    CHECK_TEXT(text_now(), "hello\n");
    CHECK(value_of("th::windows") == 1);
    CHECK(value_of("th::read_only") == 0);
    run("next_buffer", NULL);
    run("prev_buffer", NULL);
    snprintf(expect, sizeof expect, "dired: %s", tree);
    CHECK(call("th::has_buffer \"%s\"", expect) == 1);

    /* v on a file which is open already only shows it: the buffer stays
     * writable. */
    call("th::show_buffer \"%s\"", expect);
    goto_name("a.txt");
    press("v");
    CHECK(call("th::named \"a.txt\"") == 1);
    CHECK(value_of("th::read_only") == 0);
    call("th::show_buffer \"%s\"", expect);

    /* o opens it in another window, which is new when there is one. */
    call("th::show_buffer \"%s\"", expect);
    goto_name("b.c");
    press("o");
    CHECK(value_of("th::windows") == 2);
    CHECK(call("th::named \"b.c\"") == 1);
    run("next_window", NULL);
    CHECK(call("th::named \"%s\"", expect) == 1);
    goto_name("ro.txt");
    press("o");
    CHECK(value_of("th::windows") == 2);
    CHECK(call("th::named \"ro.txt\"") == 1);
    run("th::close_window", NULL);

    /* v views a file read only. */
    CHECK(call("th::has_buffer \"%s\"", expect) == 1);
    call("th::show_buffer \"%s\"", expect);
    goto_name(".hidden");
    press("v");
    CHECK(call("th::named \".hidden\"") == 1);
    CHECK(value_of("th::read_only") == 1);
    CHECK(has(last_message(), "Viewing .hidden"));
    call("th::show_buffer \"%s\"", expect);

    /* A link is followed: a link to a file opens the file, and a link to a
     * directory opens the directory. */
    goto_name("link -> a.txt");
    press("f");
    CHECK_TEXT(text_now(), "hello\n");
    call("th::show_buffer \"%s\"", expect);
    CHECK(symlink("sub", pth("tosub")) == 0);
    press("g");
    goto_name("tosub -> sub");
    CHECK(has(line_text(line_now()), "tosub -> sub"));
    press("f");
    CHECK(has(text_now(), "inner.txt"));
    snprintf(expect, sizeof expect, "dired: %s/tosub", tree);
    CHECK(call("th::named \"%s\"", expect) == 1);
    press("q");
    snprintf(expect, sizeof expect, "dired: %s", tree);
    call("th::show_buffer \"%s\"", expect);

    /* q closes the buffer. */
    press("q");
    CHECK(call("th::has_buffer \"%s\"", expect) == 0);

    /* Enter on the first line, and on a directory which cannot be read. */
    fresh();
    run("move_abs 1 1", NULL);
    send("Enter", "\r");
    CHECK_TEXT(last_message(), "There is no file on this line.");
    goto_name("sub/");
    make_fail_on("opendir", "/sub", EACCES);
    send("Enter", "\r");
    CHECK(has(last_message(), "Permission denied"));
    CHECK(has(text_now(), "total 6"));
    make_fail("", 0, 0);

    /* Leaving the editor with a dired buffer asks nothing. */
    fresh();
    CHECK(value_of("exit") == 1);
    editor.quit = 0;

    /* ^ at the root, and a path which is not a directory. */
    fresh();
    answer("/");
    run("dired::open", NULL);
    CHECK(value_of("th::named \"dired: /\"") == 1);
    CHECK(has(line_text(1), "/  total "));
    press("^");
    CHECK_TEXT(last_message(), "This is the root directory.");
    answer(pth("a.txt"));
    run("dired::open", NULL);
    CHECK(has(last_message(), "is not a directory"));
    answer(pth("missing"));
    run("dired::open", NULL);
    CHECK(has(last_message(), "No such file"));
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    run("dired::open", NULL);
    CHECK_TEXT(last_message(), "Cancelled.");
}



/* The entry "..": it is the first one but not at the root, Enter and f on it
 * show the parent directory, o shows the parent in another window, and no
 * command marks it or works on the parent through it. */
static void
test_parent_entry(void)
{
    char expect[PATH_MAX * 3];
    char sub[PATH_MAX * 3];
    struct stat before;
    struct stat after;

    fresh();
    snprintf(expect, sizeof expect, "dired: %s", tree);
    snprintf(sub, sizeof sub, "dired: %s/sub", tree);
    goto_name("sub/");
    send("Enter", "\r");
    CHECK(call("th::named \"%s\"", sub) == 1);
    CHECK_TEXT(line_text(2) + name_column() - 1, "../");
    CHECK(line_now() == 3);

    /* Enter on "..", with the cursor on the directory we came from. */
    goto_name("../");
    CHECK(line_now() == 2);
    send("Enter", "\r");
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "sub/");
    CHECK(value_of("th::windows") == 1);

    send("Enter", "\r");
    goto_name("../");
    press("f");
    CHECK(call("th::named \"%s\"", expect) == 1);

    /* o and v: o in another window, v in this one. */
    goto_name("sub/");
    send("Enter", "\r");
    goto_name("../");
    press("v");
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK(value_of("th::windows") == 1);
    goto_name("sub/");
    send("Enter", "\r");
    goto_name("../");
    press("o");
    CHECK(value_of("th::windows") == 2);
    CHECK(call("th::named \"%s\"", expect) == 1);
    run("next_window", NULL);
    CHECK(call("th::named \"%s\"", sub) == 1);
    run("next_window", NULL);
    run("th::close_window", NULL);
    call("th::show_buffer \"%s\"", expect);

    /* It cannot be marked, and no pattern marks it. */
    goto_name("../");
    press("m");
    CHECK_TEXT(last_message(), "The entry .. cannot be marked.");
    press("d");
    CHECK_TEXT(last_message(), "The entry .. cannot be marked.");
    CHECK(line_text(2)[0] == ' ');
    answer("*");
    press("%m");
    CHECK_TEXT(last_message(), "6 files marked.");
    CHECK(line_text(2)[0] == ' ');
    press("U");

    /* Rename, copy and mode do nothing on it. */
    goto_name("../");
    CHECK(stat(pth(".."), &before) == 0);
    press("R");
    CHECK_TEXT(last_message(), "There is no file on this line.");
    press("C");
    CHECK_TEXT(last_message(), "There is no file on this line.");
    press("M");
    CHECK_TEXT(last_message(), "There is no file on this line.");
    press("x");
    CHECK_TEXT(last_message(), "No files are marked for deletion.");
    CHECK(stat(pth(".."), &after) == 0);
    CHECK(before.st_mode == after.st_mode && before.st_ino == after.st_ino);

    /* It stays first with hidden names off, a pattern and another order,
     * and the cursor stays on it when the directory is drawn again. */
    press(".");
    answer("nothing like this");
    press("a");
    CHECK_TEXT(last_message(), "0 files shown.");
    CHECK_TEXT(line_text(2) + name_column() - 1, "../");
    answer("");
    press("a");
    press(".");
    press("s");
    CHECK_TEXT(line_text(2) + name_column() - 1, "../");
    goto_name("../");
    press("g");
    CHECK(line_now() == 2);

    /* The root has no entry "..". */
    answer("/");
    run("dired::open", NULL);
    CHECK(value_of("th::named \"dired: /\"") == 1);
    CHECK(strstr(text_now(), " ../\n") == NULL);
    call("th::kill_dired \"/\"");
}


/* Alt-d from a file buffer, and keys which are for the dired buffer only. */
static void
test_here_and_local_keys(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    call("th::kill_dired \"%s\"", tree);
    call("open_buffer \"%s\"", pth("b.c"));
    CHECK(call("th::named \"b.c\"") == 1);

    /* The keys of dired are not the keys of this buffer: m types an m. */
    press("m");
    CHECK_TEXT(text_now(), "m");
    run("backspace", NULL);

    send("Alt-d", "");
    snprintf(expect, sizeof expect, "dired: %s", tree);
    CHECK(call("th::named \"%s\"", expect) == 1);
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "b.c");

    /* A buffer without a file: the working directory, or the directory of
     * the dired buffer, from which it is the same directory. */
    send("Alt-d", "");
    CHECK(call("th::named \"%s\"", expect) == 1);
    run("th::show_buffer \"b.c\"", NULL);
    call("th::show_buffer \"b.c\"");
    run("delete_curr_buffer", NULL);
    press("m");
    CHECK(has(text_now(), "m"));
}


/* Names with spaces, a line feed, UTF-8 and 255 bytes. */
static void
test_odd_names(void)
{
    char longname[256];
    char text[PATH_MAX * 3];
    char line[512];
    const char *list[3];

    fresh();
    put_file(pth("sp ace"), "s", 0644, 1577836800);
    put_file(pth("new\nline"), "n", 0644, 1577836800);
    put_file(pth("\xc3\xa9t\xc3\xa9"), "u", 0644, 1577836800);
    memset(longname, 'n', 255);
    longname[255] = '\0';
    put_file(pth(longname), "l", 0644, 1577836800);
    put_file(pth("back\\slash"), "b", 0644, 1577836800);
    press("g");
    CHECK(has(text_now(), " sp ace\n"));
    CHECK(has(text_now(), " new\\nline\n"));
    CHECK(has(text_now(), " \xc3\xa9t\xc3\xa9\n"));
    snprintf(line, sizeof line, " %s\n", longname);
    CHECK(has(text_now(), line));
    CHECK(has(text_now(), " back\\slash\n"));
    CHECK(line_count() == 13);

    /* Each one can be worked on: rename the name with a space. */
    goto_name("sp ace");
    answer("with space");
    press("R");
    CHECK(exists(pth("with space")) && !exists(pth("sp ace")));
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "with space");

    /* The name with a line feed: copy, then mark and delete. */
    goto_name("new\\nline");
    answer("copy of it");
    press("C");
    CHECK(exists(pth("copy of it")));
    CHECK_TEXT(file_text(pth("copy of it")), "n");
    goto_name("new\\nline");
    press("d");
    answer_key("y");
    press("x");
    CHECK(!exists(pth("new\nline")));
    CHECK(exists(pth("copy of it")));

    /* The UTF-8 name and the long name: delete both with marks. */
    goto_name("\xc3\xa9t\xc3\xa9");
    press("d");
    goto_name(longname);
    press("d");
    goto_name("back\\slash");
    press("d");
    list[0] = "y";
    answers(list, 1);
    press("x");
    CHECK_TEXT(last_message(), "Deleted 3 files.");
    CHECK(!exists(pth("\xc3\xa9t\xc3\xa9")) && !exists(pth(longname)));
    CHECK(!exists(pth("back\\slash")));
    CHECK_TEXT(names(), ".hidden|a.txt|b.c|copy of it|link -> a.txt|ro.txt|"
               "sub/|with space");
    snprintf(text, sizeof text, "%s  total 8, 0 marked", tree);
    CHECK_TEXT(line_text(1), text);

    /* A name with a line feed in a directory which is opened with Enter. */
    CHECK(mkdir(pth("a\nb"), 0755) == 0);
    put_file(pth("a\nb/in"), "i", 0644, 1577836800);
    press("g");
    goto_name("a\\nb/");
    send("Enter", "\r");
    CHECK(has(text_now(), " in\n"));
    press("^");
    CHECK_TEXT(line_text(line_now()) + name_column() - 1, "a\\nb/");
    answer("*");
    press("%m");
    CHECK_TEXT(last_message(), "9 files marked.");
}


/* A directory with 3000 entries. */
static void
test_big(void)
{
    char name[64];
    char dir[PATH_MAX * 3];
    char text[PATH_MAX * 4];
    int i;

    snprintf(dir, sizeof dir, "%s", pth("big"));
    CHECK(mkdir(dir, 0755) == 0);
    for (i = 0; i < 3000; i++) {
        FILE *file;

        snprintf(name, sizeof name, "big/f%04d", i);
        file = fopen(pth(name), "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            CHECK(fputc('x', file) == 'x');
            CHECK(fclose(file) == 0);
        }
    }
    call("th::kill_dired \"%s\"", dir);
    answer(dir);
    run("dired::open", NULL);
    snprintf(text, sizeof text, "%s  total 3000, 0 marked", dir);
    CHECK_TEXT(line_text(1), text);
    CHECK(line_count() == 3002);
    CHECK(has(line_text(3), " f0000"));
    CHECK(has(line_text(3002), " f2999"));
    CHECK(line_now() == 3);
    press("nnn");
    CHECK(line_now() == 6);
    run("end_of_buffer", NULL);
    press("p");
    press("m");
    CHECK(line_text(3001)[0] == '*');
    answer("f29");
    press("a");
    CHECK(line_count() == 102);
    CHECK_TEXT(last_message(), "100 files shown.");
    answer("");
    press("a");
    CHECK(line_count() == 3002);
    CHECK(line_text(3001)[0] == '*');

    /* Mark all, and sort. */
    answer("f");
    press("%m");
    CHECK_TEXT(last_message(), "3000 files marked.");
    press("s");
    press("s");
    press("s");
    press("s");
    CHECK(line_count() == 3002);
    press("U");
    CHECK(line_text(6)[0] == ' ');
    call("th::kill_dired \"%s\"", dir);
    CHECK(call("delete_file \"%s\" 1", dir) == 1);
}


/* The model test: random commands on a small directory, compared with a
 * model of the names in it.  The names are n0 to n7 (files) and d0 to d3
 * (directories). */
struct model {
    char present[12];
};

static const char *const model_names[12] = {
    "n0", "n1", "n2", "n3", "n4", "n5", "n6", "n7", "d0", "d1", "d2", "d3"
};


static unsigned long seed_state;


static unsigned long
next_random(void)
{
    seed_state = seed_state * 1103515245UL + 12345UL;

    return (seed_state >> 16) & 0x7fff;
}


/* The names which the directory really has, as a string of the model. */
static void
read_directory(const char *dir, char *out)
{
    size_t i;

    for (i = 0; i < 12; i++) {
        char path[PATH_MAX * 4];

        snprintf(path, sizeof path, "%s/%s", dir, model_names[i]);
        out[i] = exists(path) ? '1' : '0';
    }
    out[12] = '\0';
}


static int
compare_model(const struct model *model, const char *dir, int step,
              unsigned long seed)
{
    char real[13];
    char wanted[13];
    size_t i;
    DIR *handle;
    struct dirent *item;
    int entries = 0;
    int count = 0;

    for (i = 0; i < 12; i++) {
        wanted[i] = model->present[i] != 0 ? '1' : '0';
        count += model->present[i] != 0;
    }
    wanted[12] = '\0';
    read_directory(dir, real);
    if (strcmp(real, wanted) != 0) {
        printf("FAILED: seed %lu step %d: directory %s, model %s\n", seed,
               step, real, wanted);
        failures++;

        return 1;
    }

    /* Nothing else is in the directory. */
    handle = opendir(dir);
    CHECK(handle != NULL);
    while (handle != NULL && (item = readdir(handle)) != NULL) {
        if (strcmp(item->d_name, ".") != 0 && strcmp(item->d_name, "..") != 0) {
            entries++;
        }
    }
    if (handle != NULL) {
        closedir(handle);
    }
    if (entries != count) {
        printf("FAILED: seed %lu step %d: %d entries, model %d\n", seed, step,
               entries, count);
        failures++;

        return 1;
    }

    /* The buffer shows the same names, one line for each. */
    if (line_count() != count + 2) {
        printf("FAILED: seed %lu step %d: %d lines, model %d\n", seed, step,
               line_count(), count + 2);
        failures++;

        return 1;
    }

    return 0;
}


static void
model_run(unsigned long seed, const char *dir, const char *outside)
{
    struct model model;
    char text[PATH_MAX * 3];
    int step;
    size_t i;

    seed_state = seed;
    memset(&model, 0, sizeof model);
    for (i = 0; i < 12; i++) {
        char path[PATH_MAX * 4];

        snprintf(path, sizeof path, "%s/%s", dir, model_names[i]);
        if (i < 8) {
            put_file(path, "x", 0644, 1577836800);
            model.present[i] = 1;
        } else if (i < 10) {
            CHECK(mkdir(path, 0755) == 0);
            model.present[i] = 1;
        }
    }
    call("th::kill_dired \"%s\"", dir);
    answer(dir);
    run("dired::open", NULL);
    for (step = 0; step < 60; step++) {
        unsigned long kind = next_random() % 7;
        size_t one = next_random() % 12;
        size_t two = next_random() % 12;
        char name[16];
        const char *ask[3];

        snprintf(name, sizeof name, "%s", model_names[one]);
        if (kind == 0 && model.present[one] != 0) {
            /* Delete one entry: mark it, execute, say yes (twice for a
             * directory). */
            snprintf(text, sizeof text, "%s", name);
            goto_name(name);
            press("d");
            ask[0] = "y";
            ask[1] = "y";
            answers(ask, 2);
            press("x");
            model.present[one] = 0;
        } else if (kind == 1 && model.present[one] != 0 &&
                   model.present[two] == 0) {
            /* Rename. */
            goto_name(name);
            answer(model_names[two]);
            press("R");
            model.present[one] = 0;
            model.present[two] = 1;
        } else if (kind == 2 && model.present[one] != 0 &&
                   model.present[two] == 0) {
            /* Copy. */
            goto_name(name);
            answer(model_names[two]);
            press("C");
            model.present[two] = 1;
        } else if (kind == 3 && model.present[one] == 0) {
            /* Make a directory. */
            answer(model_names[one]);
            press("+");
            model.present[one] = 1;
        } else if (kind == 4) {
            press("g");
        } else if (kind == 5) {
            press("s");
        } else if (kind == 6 && model.present[one] != 0) {
            /* Mark and unmark, which change no file. */
            goto_name(name);
            press("m");
            goto_name(name);
            CHECK(line_text(line_now())[0] == '*');
            press("u");
            CHECK(line_text(line_now() - 1)[0] == ' ');
        }
        if (compare_model(&model, dir, step, seed) != 0) {
            return;
        }
        if (exists(outside) == 0) {
            printf("FAILED: seed %lu step %d: the file outside is gone\n",
                   seed, step);
            failures++;

            return;
        }
    }
    snprintf(text, sizeof text, "%s", dir);
}


static void
test_model(void)
{
    static const unsigned long seeds[] = { 1, 2, 3, 4, 5, 6 };
    char dir[PATH_MAX * 3];
    char outside[PATH_MAX * 3];
    size_t i;

    snprintf(outside, sizeof outside, "%s", pth("outside.txt"));
    put_file(outside, "keep", 0644, 1577836800);
    for (i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(dir, sizeof dir, "%s", pth("model"));
        tmp_remove_tree(dir);
        CHECK(mkdir(dir, 0755) == 0);
        model_run(seeds[i], dir, outside);
        call("th::kill_dired \"%s\"", dir);
    }
    CHECK_TEXT(file_text(outside), "keep");
}



/* The layout, the picking of marked names and the marking by a pattern. */
static void
test_layout_primitives(void)
{
    char want[PATH_MAX * 4];
    char longname[256];
    char name[300];
    int i;

    tmp_remove_tree(tree);
    make_tree();
    snprintf(want, sizeof want,
             "  -rw------- tester    1 2020-02-02 02:02 .hidden\n"
             "  -rw-r--r-- tester    6 2020-01-02 03:04 a.txt\n"
             "  -rw-r--r-- tester    0 2020-01-01 00:00 b.c\n"
             "  lrwxrwxrwx tester    5 2020-01-26 00:53 link -> a.txt\n"
             "  -r--r--r-- tester    3 2020-03-05 06:07 ro.txt\n"
             "  drwxr-xr-x tester 4096 2020-01-03 00:00 sub/\n"
             "#.hidden/a.txt/b.c/link/ro.txt/sub#      #43#6#1");
    CHECK_TEXT(scall("th::layout \"%s\" 1 \"\" \"\" \"\"", tree), want);

    /* A pattern, and the marks which the names had. */
    snprintf(want, sizeof want,
             "* -rw-r--r-- tester 6 2020-01-02 03:04 a.txt\n"
             "D -r--r--r-- tester 3 2020-03-05 06:07 ro.txt\n"
             "#a.txt/ro.txt#*D#40#2#1");
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"*.txt\" "
                     "\"a.txt/b.c/ro.txt\" \"* D\"", tree), want);

    /* Marks of names which are gone are forgotten; fewer old marks than old
     * names do no harm. */
    CHECK(has(scall("th::layout \"%s\" 0 \"*.txt\" \"zzz/a.txt\" \"*\"", tree),
              "#a.txt/ro.txt#  #"));
    CHECK(has(scall("th::layout \"%s\" 0 \"*.txt\" \"a.txt/ro.txt\" \"*\"",
                    tree), "#a.txt/ro.txt#* #"));
    CHECK(has(scall("th::layout \"%s\" 0 \"*.txt\" \"a.txt/ro.txt\" \"\"",
                    tree), "#a.txt/ro.txt#  #"));

    /* Nothing matches: an empty text. */
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"nothing\" \"\" \"\"", tree),
               "###33#0#0");

    /* Name of a link with a line feed in it, and a line feed in a name. */
    CHECK(symlink("to\nwhere", pth("lnk")) == 0);
    put_file(pth("x\ny"), "q", 0644, 1577836800);
    CHECK(has(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", tree),
              " lnk -> to\\nwhere\n"));
    CHECK(has(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", tree),
              " x\\ny\n"));
    CHECK(has(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", tree),
              "#a.txt/b.c/link/lnk/ro.txt/sub/x\ny#"));
    CHECK(unlink(pth("lnk")) == 0);
    CHECK(unlink(pth("x\ny")) == 0);

    /* Failures. */
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", pth("missing")),
               "ERR");
    CHECK(has(reason(), "No such file"));
    make_fail("opendir", 0, EACCES);
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", tree), "ERR");
    CHECK(has(reason(), "Permission denied"));
    make_fail("readlink", 0, EIO);
    CHECK(has(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", tree),
              " link\n"));
    make_fail("", 0, 0);

    /* The marked names, and the names which a pattern marks. */
    CHECK_TEXT(scall("th::pick \"a/b/c/d\" \" *D*\" \"*\""), "2:b|d");
    CHECK_TEXT(scall("th::pick \"a/b/c/d\" \" *D*\" \"D\""), "1:c");
    CHECK_TEXT(scall("th::pick \"a/b/c/d\" \" *D*\" \"x\""), "0:");
    CHECK_TEXT(scall("th::pick \"a/b/c/d\" \" *D*\" \"\""), "0:");
    CHECK_TEXT(scall("th::pick \"a\" \"*\" \"*\""), "1:a");
    CHECK_TEXT(scall("th::pick \"\" \"\" \"*\""), "0:");
    CHECK_TEXT(scall("th::pick \"a/b\" \"*\" \"*\""), "1:a");
    CHECK_TEXT(scall("th::mark_match \"*.c\" \"a.c/b.h/c.c\" \"   \""),
               "2:* *");
    CHECK_TEXT(scall("th::mark_match \"b\" \"a.c/b.h/c.c\" \"D D\""),
               "1:D*D");
    CHECK_TEXT(scall("th::mark_match \"\" \"a/b\" \"D \""), "2:D*");
    CHECK_TEXT(scall("th::mark_match \"*\" \"a/b\" \"\""), "0:");

    /* Too many entries, and names which are too long for the list. */
    CHECK(mkdir(pth("many"), 0755) == 0);
    for (i = 0; i < 20001; i++) {
        int fd;

        snprintf(name, sizeof name, "many/%05d", i);
        fd = open(pth(name), O_WRONLY | O_CREAT, 0644);
        CHECK(fd >= 0);
        if (fd >= 0) {
            close(fd);
        }
    }
    snprintf(want, sizeof want, "%s", pth("many"));
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", want), "ERR");
    CHECK(has(reason(), "too many entries to show"));
    CHECK(call("th::count \"%s\" 0", want) == 20001);
    CHECK(has(scall("th::layout \"%s\" 0 \"00001\" \"\" \"\"", want),
              "#00001#"));
    CHECK(call("delete_file \"%s\" 1", want) == 1);

    CHECK(mkdir(pth("wide"), 0755) == 0);
    memset(longname, 'w', 255);
    longname[255] = '\0';
    for (i = 0; i < 4000; i++) {
        int fd;

        snprintf(name, sizeof name, "wide/%s", longname);
        snprintf(name + 5 + 250, sizeof name - 255, "%05d", i);
        fd = open(pth(name), O_WRONLY | O_CREAT, 0644);
        CHECK(fd >= 0);
        if (fd >= 0) {
            close(fd);
        }
    }
    snprintf(want, sizeof want, "%s", pth("wide"));
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"\" \"\" \"\"", want), "ERR");
    CHECK(has(reason(), "too long to show"));
    CHECK_TEXT(scall("th::layout \"%s\" 0 \"w0\" \"\" \"\"", want), "ERR");
    CHECK(call("delete_file \"%s\" 1", want) == 1);

    /* Many entries make several chunks of whole lines. */
    CHECK(mkdir(pth("chunks"), 0755) == 0);
    for (i = 0; i < 2000; i++) {
        int fd;

        snprintf(name, sizeof name, "chunks/file%05d", i);
        fd = open(pth(name), O_WRONLY | O_CREAT, 0644);
        CHECK(fd >= 0);
        if (fd >= 0) {
            close(fd);
        }
    }
    snprintf(want, sizeof want, "%s", pth("chunks"));
    CHECK_TEXT(scall("th::chunk_sizes \"%s\" 0", want), "2 0");
    CHECK(call("delete_file \"%s\" 1", want) == 1);
}


/* The keys of dired in a buffer which is not a dired buffer do nothing: no
 * text, no message and no error. */
static void
test_keys_elsewhere(void)
{
    static const char *const keys[] = {
        "key_open", "key_other", "key_view", "key_up", "key_refresh",
        "key_next", "key_previous", "key_mark", "key_unmark", "key_flag",
        "key_unmark_all", "key_mark_pattern", "key_sort", "key_narrow",
        "key_dirs_first", "key_hidden", "key_execute", "key_rename",
        "key_copy", "key_mkdir", "key_mode", "key_quit"
    };
    char before[64];
    size_t i;

    fresh();
    /* The dired buffer stays, so that its number is not used again. */
    call("open_buffer \"%s\"", pth("b.c"));
    CHECK(call("th::named \"b.c\"") == 1);
    snprintf(before, sizeof before, "%s", text_now());
    for (i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char command[64];

        snprintf(command, sizeof command, "dired::%s", keys[i]);
        script_reset(&script);
        macro_message_clear(editor.engine);
        run(command, NULL);
        CHECK(call("th::named \"b.c\"") == 1);
        CHECK(macro_message_count(editor.engine) == 0);
        CHECK_TEXT(text_now(), before);
    }

    /* Opening from a file buffer starts at the directory of the file. */
    answer(tree);
    run("dired::open", NULL);
    CHECK(call("th::named \"dired: %s\"", tree) == 1);
    call("th::show_buffer \"b.c\"");
    run("delete_curr_buffer", NULL);
    call("th::kill_dired \"%s\"", tree);
}


/* A directory with no entry at all (the root, with a pattern which matches
 * nothing), and the cursor on the line of the heading. */
static void
test_empty_and_heading(void)
{
    fresh();

    /* The cursor on the heading goes to the first entry when the directory
     * is drawn again, and to the first entry on p. */
    run("top_of_buffer", NULL);
    CHECK(line_now() == 1);
    press("g");
    CHECK(line_now() == 2);
    run("top_of_buffer", NULL);
    press("p");
    CHECK(line_now() == 2);

    answer("/");
    run("dired::open", NULL);
    CHECK(value_of("th::named \"dired: /\"") == 1);
    answer("no name has this text");
    press("a");
    CHECK_TEXT(last_message(), "0 files shown.");
    CHECK(line_count() == 1);
    CHECK(line_now() == 1);
    press("n");
    CHECK(line_now() == 1);
    press("p");
    CHECK(line_now() == 1);
    call("th::kill_dired \"/\"");
}


/* The parent of a directory just under the root is the root. */
static void
test_parent_of_top(void)
{
    answer("/usr");
    run("dired::open", NULL);
    CHECK(value_of("th::named \"dired: /usr\"") == 1);
    press("^");
    CHECK(value_of("th::named \"dired: /\"") == 1);
    CHECK(has(line_text(line_now()), "usr/"));
    call("th::kill_dired \"/\"");
    call("th::kill_dired \"/usr\"");
}


/* A name which is not a file, a directory or a link, and one which has gone
 * since the directory was drawn. */
static void
test_vanished_and_special(void)
{
    char expect[PATH_MAX * 3];

    fresh();
    CHECK(mkfifo(pth("pipe"), 0644) == 0);
    press("g");
    goto_name("pipe");
    send("Enter", "\r");
    CHECK_TEXT(last_message(), "pipe is not a file or a directory.");
    CHECK(call("th::named \"dired: %s\"", tree) == 1);

    /* The file has gone after the drawing: it cannot be opened, and the
     * deletion which was asked for fails with the reason. */
    goto_name("b.c");
    CHECK(unlink(pth("b.c")) == 0);
    send("Enter", "\r");
    snprintf(expect, sizeof expect, "%s/b.c: No such file or directory",
             tree);
    CHECK_TEXT(last_message(), expect);
    press("d");
    answer_key("y");
    press("x");
    snprintf(expect, sizeof expect, "0 done, 1 failed: %s/b.c: No such file "
             "or directory", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(!exists(pth("b.c")));
}


/* Answers and failures of the keys which change files, that the other tests
 * do not reach. */
static void
test_key_answers(void)
{
    char expect[PATH_MAX * 3];
    char where[PATH_MAX * 3];
    const char *two[2];

    fresh();

    /* Several files, and Esc at the question of the directory. */
    put_file(pth("m1"), "1", 0644, 1577836800);
    put_file(pth("m2"), "2", 0644, 1577836800);
    press("g");
    goto_name("m1");
    press("m");
    press("m");
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("R");
    CHECK_TEXT(last_message(), "Cancelled.");
    CHECK(exists(pth("m1")) && exists(pth("m2")));

    /* Several files copied to a name which is no directory. */
    answer("nowhere");
    press("C");
    snprintf(expect, sizeof expect, "%s/nowhere is not a directory.", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(!exists(pth("nowhere")));

    /* A name which is whole: it is not taken from the directory. */
    snprintf(where, sizeof where, "%s/whole", root);
    CHECK(mkdir(where, 0755) == 0);
    answer(where);
    press("R");
    CHECK_TEXT(last_message(), "Renamed 2 files.");
    CHECK(!exists(pth("m1")));
    snprintf(expect, sizeof expect, "%s/whole/m1", root);
    CHECK(exists(expect));
    CHECK(unlink(expect) == 0);
    snprintf(expect, sizeof expect, "%s/whole/m2", root);
    CHECK(unlink(expect) == 0);
    CHECK(rmdir(where) == 0);

    /* Esc at the question of the mode. */
    press("g");
    goto_name("a.txt");
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("M");
    CHECK_TEXT(last_message(), "Cancelled.");

    /* The directory cannot be made. */
    make_fail_on("mkdir", "/nomake", EACCES);
    answer("nomake");
    press("+");
    snprintf(expect, sizeof expect, "%s/nomake: Permission denied", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(!exists(pth("nomake")));
    make_fail("", 0, 0);

    /* A directory which is not deleted, and a file which fails: the report
     * gives the number skipped after the reason. */
    CHECK(mkdir(pth("kept"), 0755) == 0);
    put_file(pth("f1"), "1", 0644, 1577836800);
    press("g");
    goto_name("f1");
    press("d");
    goto_name("kept/");
    press("d");
    make_fail_on("unlink", "/f1", EACCES);
    two[0] = "y";
    two[1] = "n";
    answers(two, 2);
    press("x");
    snprintf(expect, sizeof expect, "0 done, 1 failed: %s/f1: Permission "
             "denied, 1 skipped", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(exists(pth("f1")) && exists(pth("kept")));
    make_fail("", 0, 0);

    /* A name on another system which is not whole is refused. */
    run("th::open_named \"/ssh:nohost:relative\"", NULL);
    CHECK(has(last_message(), "the remote path is not absolute"));

    CHECK(unlink(pth("f1")) == 0);
    CHECK(rmdir(pth("kept")) == 0);
}


/* A directory which is too big, or whose names are too long, is not shown:
 * the reason is the one of the layout. */
static void
test_big_refused(void)
{
    char name[PATH_MAX * 3];
    char longname[256];
    char expect[PATH_MAX * 3];
    int i;

    fresh();
    CHECK(mkdir(pth("many"), 0755) == 0);
    for (i = 0; i < 20001; i++) {
        int fd;

        snprintf(name, sizeof name, "many/%05d", i);
        fd = open(pth(name), O_WRONLY | O_CREAT, 0644);
        CHECK(fd >= 0);
        if (fd >= 0) {
            close(fd);
        }
    }
    answer(pth("many"));
    run("dired::open", NULL);
    snprintf(expect, sizeof expect, "%s/many: too many entries to show (the "
             "limit is 20000)", tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(call("th::named \"dired: %s/many\"", tree) == 0);
    CHECK(call("delete_file \"%s\" 1", pth("many")) == 1);

    CHECK(mkdir(pth("wide"), 0755) == 0);
    memset(longname, 'w', 255);
    longname[255] = '\0';
    for (i = 0; i < 4000; i++) {
        int fd;

        snprintf(name, sizeof name, "wide/%s", longname);
        snprintf(name + 5 + 250, sizeof name - 255, "%05d", i);
        fd = open(pth(name), O_WRONLY | O_CREAT, 0644);
        CHECK(fd >= 0);
        if (fd >= 0) {
            close(fd);
        }
    }
    answer(pth("wide"));
    run("dired::open", NULL);
    snprintf(expect, sizeof expect, "%s/wide: the names are too long to show",
             tree);
    CHECK_TEXT(last_message(), expect);
    CHECK(call("delete_file \"%s\" 1", pth("wide")) == 1);
    CHECK_TEXT(scall("th::pick \"a/b\" \"***\" \"*\""), "2:a|b");
}


/* The menu of the bookmarks: the second of two bookmarks is chosen with Down
 * and Enter, and the cursor goes there. */
static void
test_bookmark_menu(void)
{
    fresh();
    call("th::kill_dired \"%s\"", tree);
    call("open_buffer \"%s\"", pth("a.txt"));
    run("insert \"one\\ntwo\\nthree\\nfour\\n\"", NULL);
    run("move_abs 2 1", NULL);
    CHECK(value_of("bookmarks::drop 3") == 1);
    run("move_abs 4 2", NULL);
    CHECK(value_of("bookmarks::drop 7") == 1);
    run("move_abs 1 1", NULL);
    script_reset(&script);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(value_of("bookmarks::jump_key") == 1);
    CHECK(line_now() == 4);
    CHECK(column_now() == 2);
    run("bookmarks::clear 3", NULL);
    run("bookmarks::clear 7", NULL);
    script_reset(&script);
    CHECK(value_of("bookmarks::jump_key") == 0);
    CHECK_TEXT(last_message(), "There are no bookmarks.");
}



int
main(void)
{
    start();
    load_helpers();
    test_dir_list();
    test_file_stat();
    test_match();
    test_remote_name();
    test_make_directory();
    test_chmod();
    test_delete();
    test_copy();
    test_rename();
    test_layout_primitives();
    test_layout();
    test_marks_and_moves();
    test_marks_stay();
    test_refresh_keeps_name();
    test_sorts();
    test_patterns();
    test_read_only();
    test_execute();
    test_rename_keys();
    test_copy_keys();
    test_mkdir_and_mode();
    test_open_keys();
    test_parent_entry();
    test_here_and_local_keys();
    test_odd_names();
    test_big();
    test_model();
    test_buffer_keyboard();
    test_keys_elsewhere();
    test_empty_and_heading();
    test_parent_of_top();
    test_vanished_and_special();
    test_key_answers();
    test_big_refused();
    test_bookmark_menu();
    finish();
    if (failures != 0) {
        printf("test_dired: %d checks failed\n", failures);

        return 1;
    }
    printf("test_dired: all checks passed\n");

    return 0;
}
