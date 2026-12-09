/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * Unit test of the primitives for word processing (macro_wrap.h), of the
 * module wp (its commands and its keys in the default key table), of word wrap
 * while typing through the real start-up file, and of the module copyright,
 * all through the editor and its engine as a person reaches them.  No display
 * is needed.  The files are made in a directory which mkdtemp makes inside
 * TMPDIR, and it is removed at the end.
 */

#include "test_tmp.h"

#include "check.h"
#include "editor.h"
#include "keynames.h"

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

/* A module of the test: it runs the primitives which give their results in
 * variables, and keeps the results in variables of the module. */
static const char probe_source[] =
    "module probe {\n"
    "    int a, b, c;\n"
    "    string text;\n"
    "    void margin(void) { a = wrap_inq_margin(); }\n"
    "    void wrap_state(void)\n"
    "    {\n"
    "        a = wrap_inq_wrap();\n"
    "        b = wrap_inq_justify();\n"
    "    }\n"
    "    void set_margin_30(void) { a = wrap_set_margin(30); }\n"
    "    void set_margin_5(void) { a = wrap_set_margin(5); }\n"
    "    void set_margin_1(void) { a = wrap_set_margin(1); }\n"
    "    void set_margin_1000(void) { a = wrap_set_margin(1000); }\n"
    "    void wrap_on_2(void) { a = wrap_set_wrap(2); }\n"
    "    void marked(void)\n"
    "    {\n"
    "        int l1, c1, l2, c2;\n"
    "\n"
    "        a = inq_marked(l1, c1, l2, c2);\n"
    "    }\n"
    "    void first_end(void)\n"
    "    {\n"
    "        int l1, c1, l2, c2;\n"
    "\n"
    "        a = inq_marked(l1, c1, l2, c2);\n"
    "        b = c1;\n"
    "        c = l1;\n"
    "    }\n"
    "    void typed_then_paragraph(void)\n"
    "    {\n"
    "        move_abs(1, 1);\n"
    "        insert(\"z\");\n"
    "        wrap_paragraph();\n"
    "    }\n"
    "    void paragraph_then_typed(void)\n"
    "    {\n"
    "        move_abs(1, 1);\n"
    "        wrap_paragraph();\n"
    "        insert(\"z\");\n"
    "    }\n"
    "    void set_margin_big(void) { a = wrap_set_margin(1001); }\n"
    "    void wrap_on(void) { a = wrap_set_wrap(1); }\n"
    "    void wrap_off(void) { a = wrap_set_wrap(0); }\n"
    "    void justify_on(void) { a = wrap_set_justify(7); }\n"
    "    void justify_off(void) { a = wrap_set_justify(0); }\n"
    "    void paragraph(void) { a = wrap_paragraph(); }\n"
    "    void center(void) { a = wrap_center_line(); }\n"
    "    void typed(void) { a = wrap_typed(); }\n"
    "    void formatted(void) { text = wrap_text(\"aaa bbb ccc\\n\", 7, 0); }\n"
    "    void formatted_justified(void)\n"
    "    {\n"
    "        text = wrap_text(\"aa bb cc ddd\\n\", 11, 1);\n"
    "    }\n"
    "    void formatted_bad(void) { text = wrap_text(\"a\", 1, 0); }\n"
    "    void formatted_empty(void) { text = wrap_text(\"\", 20, 0); }\n"
    "    void two_buffers(void)\n"
    "    {\n"
    "        int first, second;\n"
    "\n"
    "        first = inq_buffer();\n"
    "        wrap_set_margin(30);\n"
    "        wrap_set_wrap(1);\n"
    "        second = create_buffer(\"other\", \"\", 1);\n"
    "        set_buffer(second);\n"
    "        a = wrap_inq_margin();\n"
    "        b = wrap_inq_wrap();\n"
    "        wrap_set_margin(40);\n"
    "        set_buffer(first);\n"
    "        c = wrap_inq_margin() * 100 + wrap_inq_wrap();\n"
    "        set_buffer(second);\n"
    "        c = c * 100000 + wrap_inq_margin();\n"
    "        set_buffer(first);\n"
    "    }\n"
    "    void margin_from_answer(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"  40 \");\n"
    "        b = wrap_inq_margin();\n"
    "    }\n"
    "    void margin_from_cursor(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"\");\n"
    "        b = wrap_inq_margin();\n"
    "    }\n"
    "    void margin_from_bad(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"abc\");\n"
    "        b = wrap_inq_margin();\n"
    "    }\n"
    "    void margin_from_one(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"1\");\n"
    "        b = wrap_inq_margin();\n"
    "    }\n"
    "    void style(void)\n"
    "    {\n"
    "        text = copyright::style_of(\"Makefile\", \"\");\n"
    "    }\n"
    "}\n";


static void
start(struct editor *editor, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(macro_load_string(editor->engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    view_goto(&editor->view, 0, 0);
}


static void
finish(struct editor *editor)
{
    editor_free(editor);
}


static int
buffer_is(const struct editor *editor, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(editor->buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0) {
        printf("  buffer has \"");
        if (got != NULL) {
            fwrite(got, 1, length, stdout);
        }
        printf("\", wanted \"%s\"\n", text);
    }
    free(got);

    return same;
}


static void
run(struct editor *editor, const char *command)
{
    CHECK(editor_command(editor, command) == 0);
}


static int64_t
probe_int(const struct editor *editor, const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor->engine, full);
    CHECK(value != NULL);

    return value != NULL ? value->i : -12345;
}


static const char *
probe_string(const struct editor *editor, const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor->engine, full);
    CHECK(value != NULL && value->s != NULL);

    return value != NULL && value->s != NULL ? value->s : "";
}


static int
cursor_is(const struct editor *editor, size_t line, size_t column)
{
    if (editor->view.line != line || editor->view.column != column) {
        printf("  cursor at %zu,%zu, wanted %zu,%zu\n", editor->view.line,
               editor->view.column, line, column);
    }

    return editor->view.line == line && editor->view.column == column;
}


static void
type_text(struct editor *editor, const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;

    while (at < length) {
        char one[8];
        size_t size = buffer_char_length(text, length, at);

        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == ' ') {
            editor_key(editor, "space", " ", 0);
        } else {
            editor_key(editor, one, one, 0);
        }
    }
}


static void
press_alt(struct editor *editor, const char *name)
{
    editor_key(editor, name, "", MOD_ALT);
}


/* The settings. */
static void
test_settings(void)
{
    struct editor editor;

    start(&editor, "text\n");
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 70);
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 0 && probe_int(&editor, "b") == 0);

    run(&editor, "probe::set_margin_30");
    CHECK(probe_int(&editor, "a") == 70);
    run(&editor, "probe::set_margin_5");
    CHECK(probe_int(&editor, "a") == 30);
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 5);
    CHECK(editor_command(&editor, "probe::set_margin_1") != 0);
    CHECK(strstr(editor.message, "wrap_set_margin") != NULL);
    CHECK(editor_command(&editor, "probe::set_margin_big") != 0);
    run(&editor, "probe::set_margin_1000");
    CHECK(probe_int(&editor, "a") == 5);
    run(&editor, "probe::set_margin_5");
    CHECK(probe_int(&editor, "a") == 1000);
    run(&editor, "probe::wrap_on_2");
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 1);
    run(&editor, "probe::wrap_off");
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 5);

    run(&editor, "probe::wrap_on");
    CHECK(probe_int(&editor, "a") == 0);
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 1);
    run(&editor, "probe::wrap_on");
    CHECK(probe_int(&editor, "a") == 1);
    run(&editor, "probe::wrap_off");
    CHECK(probe_int(&editor, "a") == 1);
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 0);

    run(&editor, "probe::justify_on");
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "b") == 1);
    run(&editor, "probe::justify_off");
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "b") == 0);

    /* The settings belong to the buffer. */
    run(&editor, "probe::two_buffers");
    CHECK(probe_int(&editor, "a") == 70);
    CHECK(probe_int(&editor, "b") == 0);
    CHECK(probe_int(&editor, "c") == 3001 * 100000 + 40);
    finish(&editor);
}


static void
test_wrap_text(void)
{
    struct editor editor;

    start(&editor, "");
    run(&editor, "probe::formatted");
    CHECK_TEXT(probe_string(&editor, "text"), "aaa bbb\nccc\n");
    run(&editor, "probe::formatted_justified");
    CHECK_TEXT(probe_string(&editor, "text"), "aa  bb   cc\nddd\n");
    run(&editor, "probe::formatted_empty");
    CHECK_TEXT(probe_string(&editor, "text"), "");
    CHECK(editor_command(&editor, "probe::formatted_bad") != 0);
    CHECK(strstr(editor.message, "wrap_text") != NULL);
    finish(&editor);
}


/* The primitive wrap_paragraph: the paragraph, the block, the cursor, undo. */
static void
test_paragraph(void)
{
    struct editor editor;

    start(&editor, "aaa bbb\nccc\nddd\n\neee\nfff\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 1);
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd\n\neee\nfff\n"));
    CHECK(cursor_is(&editor, 1, 0));

    /* On an empty line there is nothing to do. */
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd\n\neee\nfff\n"));
    CHECK(cursor_is(&editor, 1, 0));

    /* The cursor in the middle of the paragraph; the last paragraph leaves
     * the cursor after its last line. */
    run(&editor, "move_abs 4 2");
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 1);
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd\n\neee fff\n"));
    CHECK(cursor_is(&editor, 3, 0));

    /* The whole command is one step of undo, and so is redo. */
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd\n\neee\nfff\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "aaa bbb\nccc\nddd\n\neee\nfff\n"));
    run(&editor, "redo 1");
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd\n\neee\nfff\n"));
    finish(&editor);

    /* A block of lines: the paragraphs in it, and only those; the mark goes. */
    start(&editor, "a\nb\n\nc\nd\ne\nf\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "move_abs 2 1");
    run(&editor, "mark 3");
    run(&editor, "move_abs 5 1");
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 1);
    CHECK(buffer_is(&editor, "a\nb\n\nc d\ne\nf\n"));
    CHECK(cursor_is(&editor, 4, 0));
    run(&editor, "probe::marked");
    CHECK(probe_int(&editor, "a") == 0);
    run(&editor, "move_abs 1 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b\n\nc d\ne\nf\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a\nb\n\nc d\ne\nf\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a\nb\n\nc\nd\ne\nf\n"));
    finish(&editor);

    /* A mark of characters takes the line of the character under its last
     * end; when that is the end of a line, the line end is marked, but the
     * next line is not.  A non-inclusive mark does not take the line of the
     * place where it ends, when that is its start.  A column mark takes the
     * lines of its two ends. */
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "mark 1");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b c\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 2");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b\nc\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "mark 4");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b\nc\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "move_abs 2 1");
    run(&editor, "drop_anchor 2");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a\nb c\nd\n"));
    finish(&editor);

    /* An empty mark does nothing and goes away. */
    start(&editor, "a\nb\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "drop_anchor 4");
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, "a\nb\n"));
    run(&editor, "probe::marked");
    CHECK(probe_int(&editor, "a") == 0);
    finish(&editor);

    /* The command is a step of undo of its own: the typing before it and the
     * typing after it do not join it. */
    start(&editor, "a\nb\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "probe::typed_then_paragraph");
    CHECK(buffer_is(&editor, "za b\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "za\nb\n"));
    finish(&editor);
    start(&editor, "a\nb\n");
    run(&editor, "wrap_set_margin 20");
    run(&editor, "probe::paragraph_then_typed");
    CHECK(buffer_is(&editor, "a b\nz"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a b\n"));
    finish(&editor);

    /* The justify setting and the line ends are used. */
    start(&editor, "aa bb cc ddd\r\neee\r\n");
    run(&editor, "wrap_set_margin 11");
    run(&editor, "wrap_set_justify 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "aa  bb   cc\r\nddd eee\r\n"));
    finish(&editor);
}


static void
test_center(void)
{
    struct editor editor;

    start(&editor, "a\nabc\n");
    run(&editor, "wrap_set_margin 11");
    run(&editor, "move_abs 2 3");
    run(&editor, "probe::center");
    CHECK(probe_int(&editor, "a") == 1);
    CHECK(buffer_is(&editor, "a\n    abc\n"));
    CHECK(cursor_is(&editor, 1, 6));

    /* One step of undo. */
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a\nabc\n"));
    run(&editor, "redo 1");
    CHECK(buffer_is(&editor, "a\n    abc\n"));

    /* Beyond the last line there is nothing to center. */
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::center");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, "a\n    abc\n"));
    finish(&editor);
}


/* The cursor of the centered line: C168.  Each case is the text of the line,
 * the column of the cursor before (counted from one in the call of move_abs),
 * the margin, the text after centering and the column after (from zero). */
struct center_cursor_case {
    const char *before;
    int column;
    const char *margin;
    const char *after;
    size_t cursor;
};

static const struct center_cursor_case center_cursor_cases[] = {
    /* At the start of the text, in the middle, on the last character. */
    { "abc\n", 1, "11", "    abc\n", 4 },
    { "abc\n", 2, "11", "    abc\n", 5 },
    { "abc\n", 3, "11", "    abc\n", 6 },
    /* After the end of the text: the same distance from the end. */
    { "abc\n", 4, "11", "    abc\n", 7 },
    { "abc\n", 7, "11", "    abc\n", 10 },
    /* In the blanks before the text: the start of the text. */
    { "      abc\n", 2, "11", "    abc\n", 4 },
    { "  abc\n", 1, "11", "    abc\n", 4 },
    /* The text moves to the left, because it was indented too far. */
    { "          abc\n", 12, "11", "    abc\n", 5 },
    /* The blanks at the end are removed; the cursor in them keeps the
       distance from the end of the text. */
    { "abc   \n", 5, "11", "    abc\n", 8 },
    /* A line wider than the margin: no indent, the cursor moves left. */
    { "   abcdefghijkl\n", 7, "11", "abcdefghijkl\n", 3 },
    { "abcdefghijkl\n", 5, "11", "abcdefghijkl\n", 4 },
    /* An empty line and a line of blanks: the cursor stays at the start. */
    { "\n", 1, "11", "\n", 0 },
    { "    \n", 3, "11", "\n", 0 },
    /* A tab before the text. */
    { "\tabc\n", 1, "11", "    abc\n", 4 },
};


static void
test_center_cursor(void)
{
    size_t i;

    for (i = 0; i < sizeof center_cursor_cases / sizeof center_cursor_cases[0];
         i++) {
        const struct center_cursor_case *test = &center_cursor_cases[i];
        struct editor editor;
        char command[64];

        start(&editor, test->before);
        snprintf(command, sizeof command, "wrap_set_margin %s", test->margin);
        run(&editor, command);
        snprintf(command, sizeof command, "move_abs 1 %d", test->column);
        run(&editor, command);
        run(&editor, "probe::center");
        CHECK(buffer_is(&editor, test->after));
        CHECK(cursor_is(&editor, 0, test->cursor));
        finish(&editor);
    }
}


/* The anchor of a mark in the centered line keeps its place in the text, as
 * the cursor does (C169): the blanks which the centering adds must not fall
 * into a marked block which starts at the text.  Each case is the text, the
 * kind of the mark, the column of the anchor and the column after (both from
 * one).  The cursor is far to the right, so that the anchor is the first
 * end. */
struct center_mark_case {
    const char *before;
    const char *kind;
    int column;
    int after;
};

static const struct center_mark_case center_mark_cases[] = {
    /* At the start of the text, inside it, at its end, beyond its end. */
    { "abc\n", "1", 1, 5 },
    { "abc\n", "1", 3, 7 },
    { "abc\n", "1", 4, 8 },
    { "abc\n", "1", 7, 11 },
    /* In the blanks before the text. */
    { "  abc\n", "1", 2, 5 },
    { "      abc\n", "1", 4, 5 },
    /* The other kinds of mark which have a column. */
    { "abc\n", "4", 1, 5 },
    { "abc\n", "2", 3, 7 },
    /* A line wider than the margin: no indent, the anchor moves left. */
    { "   abcdefghijkl\n", "1", 6, 3 },
    /* A line of blanks: the anchor goes to the start. */
    { "    \n", "1", 3, 1 },
};


static void
test_center_mark(void)
{
    size_t i;

    for (i = 0; i < sizeof center_mark_cases / sizeof center_mark_cases[0];
         i++) {
        const struct center_mark_case *test = &center_mark_cases[i];
        struct editor editor;
        char command[64];

        start(&editor, test->before);
        run(&editor, "wrap_set_margin 11");
        snprintf(command, sizeof command, "move_abs 1 %d", test->column);
        run(&editor, command);
        snprintf(command, sizeof command, "mark %s", test->kind);
        run(&editor, command);
        run(&editor, "move_abs 1 30");
        run(&editor, "probe::center");
        run(&editor, "probe::first_end");
        CHECK(probe_int(&editor, "c") == 1);
        CHECK(probe_int(&editor, "b") == test->after);
        finish(&editor);
    }

    /* A mark in another line stays where it is. */
    {
        struct editor editor;

        start(&editor, "xyz\nabc\n");
        run(&editor, "wrap_set_margin 11");
        run(&editor, "move_abs 1 2");
        run(&editor, "mark 1");
        run(&editor, "move_abs 2 30");
        run(&editor, "probe::center");
        run(&editor, "probe::first_end");
        CHECK(probe_int(&editor, "c") == 1);
        CHECK(probe_int(&editor, "b") == 2);
        finish(&editor);
    }
}


/* Word wrap while typing, through the start-up file. */
static void
test_typing(void)
{
    struct editor editor;

    start(&editor, "");
    run(&editor, "wrap_set_margin 10");

    /* Wrap off: the line grows. */
    type_text(&editor, "hello world foo bar");
    CHECK(buffer_is(&editor, "hello world foo bar"));

    finish(&editor);

    start(&editor, "");
    run(&editor, "wrap_set_margin 10");
    run(&editor, "wrap_set_wrap 1");
    type_text(&editor, "hello world foo bar");
    CHECK(buffer_is(&editor, "hello\nworld foo\nbar"));
    CHECK(cursor_is(&editor, 2, 3));

    /* The key which broke the line is one step of undo. */
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "hello\nworld foo\nb"));
    finish(&editor);

    /* The break when the last character crosses the margin. */
    start(&editor, "");
    run(&editor, "wrap_set_margin 10");
    run(&editor, "wrap_set_wrap 1");
    type_text(&editor, "hello worl");
    CHECK(buffer_is(&editor, "hello worl"));
    type_text(&editor, "d");
    CHECK(buffer_is(&editor, "hello\nworld"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "hello worl"));
    finish(&editor);

    /* A blank typed past the margin does not break; the next letter does. */
    start(&editor, "");
    run(&editor, "wrap_set_margin 5");
    run(&editor, "wrap_set_wrap 1");
    type_text(&editor, "abcde ");
    CHECK(buffer_is(&editor, "abcde "));
    type_text(&editor, "f");
    CHECK(buffer_is(&editor, "abcde\nf"));
    finish(&editor);

    /* A word wider than the margin stays whole. */
    start(&editor, "");
    run(&editor, "wrap_set_margin 4");
    run(&editor, "wrap_set_wrap 1");
    type_text(&editor, "abcdefgh");
    CHECK(buffer_is(&editor, "abcdefgh"));
    finish(&editor);

    /* The indent of the line goes on, UTF-8 counts one column. */
    start(&editor, "");
    run(&editor, "wrap_set_margin 8");
    run(&editor, "wrap_set_wrap 1");
    type_text(&editor, "  \xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0");
    CHECK(buffer_is(&editor,
                    "  \xc3\xa9\xc3\xa9\xc3\xa9\n  \xc3\xa0\xc3\xa0\xc3\xa0"));
    finish(&editor);

    /* Text typed in the middle of a line is not wrapped. */
    start(&editor, "aaa bbb ccc ddd\n");
    run(&editor, "wrap_set_margin 8");
    run(&editor, "wrap_set_wrap 1");
    run(&editor, "move_abs 1 2");
    type_text(&editor, "x");
    CHECK(buffer_is(&editor, "axaa bbb ccc ddd\n"));
    finish(&editor);

    /* A blank typed at the end of a line which is too wide does not break
     * it; the next character does. */
    start(&editor, "aaa bbb ccc ddd\n");
    run(&editor, "wrap_set_margin 8");
    run(&editor, "wrap_set_wrap 1");
    run(&editor, "move_abs 1 16");
    type_text(&editor, " ");
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd \n"));
    type_text(&editor, "e");
    CHECK(buffer_is(&editor, "aaa bbb\nccc ddd\ne\n"));
    finish(&editor);

    /* The key of a command does not type, so it does not wrap. */
    start(&editor, "aaa bbb ccc\n");
    run(&editor, "wrap_set_margin 8");
    run(&editor, "wrap_set_wrap 1");
    run(&editor, "end_of_line");
    run(&editor, "probe::typed");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, "aaa bbb ccc\n"));
    finish(&editor);
}


/* The commands of the module wp and their keys. */
static void
test_module(void)
{
    struct editor editor;

    start(&editor, "aaa\nbbb\nccc\n");
    run(&editor, "wrap_set_margin 20");
    press_alt(&editor, "Alt-f");
    CHECK(buffer_is(&editor, "aaa bbb ccc\n"));
    CHECK(cursor_is(&editor, 1, 0));
    run(&editor, "move_abs 1 1");
    press_alt(&editor, "Alt-h");
    CHECK(buffer_is(&editor, "    aaa bbb ccc\n"));
    run(&editor, "undo 1");

    /* The keys of wrap and justify. */
    press_alt(&editor, "Alt-g");
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 1);
    CHECK(strstr(editor.message, "Word wrap on") != NULL);
    press_alt(&editor, "Alt-g");
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(strstr(editor.message, "Word wrap off") != NULL);
    editor_key(&editor, "Shift-F2", "", MOD_SHIFT);
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "b") == 1);
    editor_key(&editor, "Shift-F2", "", MOD_SHIFT);
    run(&editor, "probe::wrap_state");
    CHECK(probe_int(&editor, "b") == 0);

    /* No paragraph: a message. */
    run(&editor, "move_abs 2 1");
    press_alt(&editor, "Alt-f");
    CHECK(strstr(editor.message, "no paragraph") != NULL);

    /* The margin from an answer. */
    run(&editor, "probe::margin_from_answer");
    CHECK(probe_int(&editor, "a") == 40 && probe_int(&editor, "b") == 40);
    run(&editor, "move_abs 1 13");
    run(&editor, "probe::margin_from_cursor");
    CHECK(probe_int(&editor, "a") == 13 && probe_int(&editor, "b") == 13);
    run(&editor, "probe::margin_from_bad");
    CHECK(probe_int(&editor, "a") == 0 && probe_int(&editor, "b") == 13);
    CHECK(editor.message_is_error != 0);
    run(&editor, "probe::margin_from_one");
    CHECK(probe_int(&editor, "a") == 0 && probe_int(&editor, "b") == 13);

    /* Without a way to ask (no display) the margin key is cancelled. */
    press_alt(&editor, "Alt-r");
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 13);
    finish(&editor);
}


/* Run the copyright macro on a file of the given name with the given
 * text; the buffer afterwards is compared to "want". */
static void
copyright_case(const char *name, const char *text, const char *want,
               int added)
{
    struct editor editor;
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 2 + 32];
    FILE *file;

    tmp_path(path, sizeof path, "", name);
    file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file == NULL) {
        return;
    }
    fwrite(text, 1, strlen(text), file);
    fclose(file);

    start(&editor, "");
    snprintf(command, sizeof command, "edit_file \"%s\"", path);
    run(&editor, command);
    run(&editor, "copyright::add");
    if (buffer_is(&editor, want) == 0) {
        printf("  case %s\n", name);
    }
    CHECK(buffer_is(&editor, want));
    CHECK((added != 0) == (strstr(editor.message, "is added") != NULL));

    /* The second time it finds the notice. */
    run(&editor, "copyright::add");
    CHECK(buffer_is(&editor, want));
    CHECK(strstr(editor.message, "there already") != NULL);
    finish(&editor);
}


#define C_NOTICE                                                          \
    "/*\n * Copyright (c) 2026 Logic Magicians Software\n *\n"            \
    " * lmsb is free software: you can redistribute it and/or modify it "    \
    "under\n * the terms of the GNU General Public License as published " \
    "by the Free\n * Software Foundation, either version 3 of the "       \
    "License, or (at your option)\n * any later version.\n *\n"           \
    " * lmsb is distributed in the hope that it will be useful, but "        \
    "WITHOUT ANY\n * WARRANTY; without even the implied warranty of "     \
    "MERCHANTABILITY or FITNESS\n * FOR A PARTICULAR PURPOSE.  See the "  \
    "GNU General Public License for more\n * details.\n *\n"              \
    " * You should have received a copy of the GNU General Public "       \
    "License along\n * with lmsb.  If not, see "                             \
    "<https://www.gnu.org/licenses/>.\n */\n\n"

#define HASH_NOTICE                                                       \
    "# Copyright (c) 2026 Logic Magicians Software\n#\n"                  \
    "# lmsb is free software: you can redistribute it and/or modify it "     \
    "under\n# the terms of the GNU General Public License as published "  \
    "by the Free\n# Software Foundation, either version 3 of the "        \
    "License, or (at your option)\n# any later version.\n#\n"             \
    "# lmsb is distributed in the hope that it will be useful, but "         \
    "WITHOUT ANY\n# WARRANTY; without even the implied warranty of "      \
    "MERCHANTABILITY or FITNESS\n# FOR A PARTICULAR PURPOSE.  See the "   \
    "GNU General Public License for more\n# details.\n#\n"                \
    "# You should have received a copy of the GNU General Public "        \
    "License along\n# with lmsb.  If not, see "                              \
    "<https://www.gnu.org/licenses/>.\n\n"

#define PLAIN_NOTICE                                                      \
    "Copyright (c) 2026 Logic Magicians Software\n\n"                     \
    "lmsb is free software: you can redistribute it and/or modify it "       \
    "under\nthe terms of the GNU General Public License as published "    \
    "by the Free\nSoftware Foundation, either version 3 of the "          \
    "License, or (at your option)\nany later version.\n\n"                \
    "lmsb is distributed in the hope that it will be useful, but "           \
    "WITHOUT ANY\nWARRANTY; without even the implied warranty of "        \
    "MERCHANTABILITY or FITNESS\nFOR A PARTICULAR PURPOSE.  See the "     \
    "GNU General Public License for more\ndetails.\n\n"                   \
    "You should have received a copy of the GNU General Public "          \
    "License along\nwith lmsb.  If not, see "                                \
    "<https://www.gnu.org/licenses/>.\n\n"


static void
test_copyright(void)
{
    struct editor editor;
    char text[4096];
    char want[8192];
    size_t i;
    size_t lines = 0;

    copyright_case("t.c", "int x;\n", C_NOTICE "int x;\n", 1);
    copyright_case("t.H", "int x;\n", C_NOTICE "int x;\n", 1);
    copyright_case("t.cb", "module t {\n}\n", C_NOTICE "module t {\n}\n", 1);
    copyright_case("t.py", "x = 1\n", HASH_NOTICE "x = 1\n", 1);
    copyright_case("t.keys", "<F1> a\n", HASH_NOTICE "<F1> a\n", 1);
    copyright_case("Makefile", "all:\n", HASH_NOTICE "all:\n", 1);
    copyright_case("t.txt", "text\n", PLAIN_NOTICE "text\n", 1);
    copyright_case("t.unknownkind", "text\n", PLAIN_NOTICE "text\n", 1);
    copyright_case("noextension", "text\n", PLAIN_NOTICE "text\n", 1);

    /* A script which starts with the interpreter line. */
    copyright_case("t.sh", "#!/bin/bash\nset -e\n",
                   "#!/bin/bash\n" HASH_NOTICE "set -e\n", 1);
    copyright_case("short.sh", "#!/bin/sh\n", "#!/bin/sh\n" HASH_NOTICE, 1);
    copyright_case("short2.sh", "#!/bin/sh", "#!/bin/sh\n" HASH_NOTICE, 1);

    /* An empty file gets the notice. */
    copyright_case("empty.c", "", C_NOTICE, 1);

    /* The notice is there: nothing changes, also when it is on line 40. */
    copyright_case("done.c", C_NOTICE "int x;\n", C_NOTICE "int x;\n", 0);
    copyright_case("done.txt", "Copyright (c) 2026 Logic Magicians "
                   "Software\nrest\n", "Copyright (c) 2026 Logic Magicians "
                   "Software\nrest\n", 0);
    text[0] = '\0';
    for (i = 0; i < 39; i++) {
        strcat(text, "x\n");
    }
    strcat(text, "Logic Magicians Software\n");
    copyright_case("line40.txt", text, text, 0);

    /* On line 41 it is too far down: the notice is added. */
    strcpy(text, "");
    for (i = 0; i < 40; i++) {
        strcat(text, "x\n");
    }
    strcat(text, "Logic Magicians Software\n");
    snprintf(want, sizeof want, "%s%s", PLAIN_NOTICE, text);
    copyright_case("line41.txt", text, want, 1);

    /* The cursor keeps its place in the text, and one undo takes the notice
     * away. */
    {
        char path[PATH_MAX * 2];
        char command[PATH_MAX * 2 + 32];
        FILE *file;

        tmp_path(path, sizeof path, "", "cursor.c");
        file = fopen(path, "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            fputs("one\ntwo\nthree\n", file);
            fclose(file);
            start(&editor, "");
            snprintf(command, sizeof command, "edit_file \"%s\"", path);
            run(&editor, command);
            run(&editor, "move_abs 2 3");
            run(&editor, "copyright::add");
            for (i = 0; C_NOTICE[i] != '\0'; i++) {
                if (C_NOTICE[i] == '\n') {
                    lines++;
                }
            }
            CHECK(cursor_is(&editor, 1 + lines, 2));
            run(&editor, "undo 1");
            run(&editor, "move_abs 1 2");
            run(&editor, "copyright::add");
            CHECK(cursor_is(&editor, 0 + lines, 1));
            run(&editor, "undo 1");
            CHECK(buffer_is(&editor, "one\ntwo\nthree\n"));
            finish(&editor);
        }
    }

    /* The style of a name. */
    start(&editor, "");
    run(&editor, "probe::style");
    CHECK_TEXT(probe_string(&editor, "text"), "hash");
    finish(&editor);
}


int
main(void)
{
    if (tmp_make_root("bwrap") != 0) {
        return 1;
    }
    test_settings();
    test_wrap_text();
    test_paragraph();
    test_center();
    test_center_cursor();
    test_center_mark();
    test_typing();
    test_module();
    test_copyright();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_wrap: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_wrap: all checks passed\n");

    return 0;
}
