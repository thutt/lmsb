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
#include "conv.h"
#include "keynames.h"
#include "unused.h"
#include <inttypes.h>
#include <stdint.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

/* A module of the test: it runs the primitives which give their results in
 * variables, and keeps the results in variables of the module. */
static const char probe_source[] =
    "module probe {\n"
    "    int a, b, c;\n"
    "    string text;\n"
    "    void margin(void) { a = wp::inq_margin(); }\n"
    "    void wrap_state(void)\n"
    "    {\n"
    "        a = bool_to_int(wp::inq_wrap());\n"
    "        b = bool_to_int(wp::inq_justify());\n"
    "    }\n"
    "    void set_margin_30(void) { a = wp::set_margin(30); }\n"
    "    void set_margin_5(void) { a = wp::set_margin(5); }\n"
    "    void set_margin_1(void) { a = wp::set_margin(1); }\n"
    "    void set_margin_1000(void) { a = wp::set_margin(1000); }\n"
    "    void wrap_on_2(void) { a = bool_to_int(wp::set_wrap(2)); }\n"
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
    "    void both_ends(void)\n"
    "    {\n"
    "        int l1, c1, l2, c2;\n"
    "\n"
    "        a = inq_marked(l1, c1, l2, c2);\n"
    "        b = c1;\n"
    "        c = c2;\n"
    "    }\n"
    "    void typed_then_paragraph(void)\n"
    "    {\n"
    "        move_abs(1, 1);\n"
    "        insert(\"z\");\n"
    "        wp::paragraph();\n"
    "    }\n"
    "    void paragraph_then_typed(void)\n"
    "    {\n"
    "        move_abs(1, 1);\n"
    "        wp::paragraph();\n"
    "        insert(\"z\");\n"
    "    }\n"
    "    void set_margin_big(void) { a = wp::set_margin(1001); }\n"
    "    void wrap_on(void) { a = bool_to_int(wp::set_wrap(1)); }\n"
    "    void wrap_off(void) { a = bool_to_int(wp::set_wrap(0)); }\n"
    "    void justify_on(void) { a = bool_to_int(wp::set_justify(7)); }\n"
    "    void justify_off(void) { a = bool_to_int(wp::set_justify(0)); }\n"
    "    void paragraph(void) { a = wp::paragraph(); }\n"
    "    void center(void) { a = bool_to_int(wp::center_line()); }\n"
    "    void typed(void) { a = wp::typed(); }\n"
    "    void format_all(void)\n"
    "    {\n"
    "        a = 0;\n"
    "        if (buffer_line_count() == 0) {\n"
    "            return;\n"
    "        }\n"
    "        top_of_buffer();\n"
    "        drop_anchor(3);\n"
    "        end_of_buffer();\n"
    "        a = wp::paragraph();\n"
    "    }\n"
    "    void block(int first, int last)\n"
    "    {\n"
    "        move_abs(first, 1);\n"
    "        drop_anchor(3);\n"
    "        move_abs(last, 1);\n"
    "        a = wp::paragraph();\n"
    "    }\n"
    "    void centered(string line, int left, int margin)\n"
    "    {\n"
    "        text = wp::center_text(line, left, margin);\n"
    "    }\n"
    "    void tail_two(void)\n"
    "    {\n"
    "        list l;\n"
    "\n"
    "        list_append(l, \"x\");\n"
    "        list_append(l, \"y\");\n"
    "        a = buffer_set_lines(2, 1, l);\n"
    "    }\n"
    "    void head_one(void)\n"
    "    {\n"
    "        list l;\n"
    "\n"
    "        list_append(l, \"n\");\n"
    "        a = buffer_set_lines(1, 0, l);\n"
    "    }\n"
    "    void formatted(void)\n"
    "    {\n"
    "        text = wp::format_text(\"aaa bbb ccc\\n\", 7, 0);\n"
    "    }\n"
    "    void formatted_justified(void)\n"
    "    {\n"
    "        text = wp::format_text(\"aa bb cc ddd\\n\", 11, 1);\n"
    "    }\n"
    "    void formatted_tab(void)\n"
    "    {\n"
    "        text = wp::format_text(\"\\tone two three\\n\", 20, 0);\n"
    "    }\n"
    "    void formatted_tab_blank(void)\n"
    "    {\n"
    "        text = wp::format_text(\"\\t one two three four\\n\", 20, 0);\n"
    "    }\n"
    "    void mark_all(void)\n"
    "    {\n"
    "        drop_anchor(3);\n"
    "        a = wp::paragraph();\n"
    "    }\n"
    "    void formatted_bad(void) { text = wp::format_text(\"a\", 1, 0); }\n"
    "    void formatted_empty(void) { text = wp::format_text(\"\", 20, 0); }\n"
    "    void two_buffers(void)\n"
    "    {\n"
    "        int first, second;\n"
    "\n"
    "        first = inq_buffer();\n"
    "        wp::set_margin(30);\n"
    "        wp::set_wrap(1);\n"
    "        second = create_buffer(\"other\", \"\", 1);\n"
    "        set_buffer(second);\n"
    "        a = wp::inq_margin();\n"
    "        b = bool_to_int(wp::inq_wrap());\n"
    "        wp::set_margin(40);\n"
    "        set_buffer(first);\n"
    "        c = wp::inq_margin() * 100 +\n"
    "            bool_to_int(wp::inq_wrap());\n"
    "        set_buffer(second);\n"
    "        c = c * 100000 + wp::inq_margin();\n"
    "        set_buffer(first);\n"
    "    }\n"
    "    void margin_from_answer(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"  40 \");\n"
    "        b = wp::inq_margin();\n"
    "    }\n"
    "    void margin_from_cursor(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"\");\n"
    "        b = wp::inq_margin();\n"
    "    }\n"
    "    void margin_from_bad(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"abc\");\n"
    "        b = wp::inq_margin();\n"
    "    }\n"
    "    void margin_from_one(void)\n"
    "    {\n"
    "        a = wp::set_margin_from(\"1\");\n"
    "        b = wp::inq_margin();\n"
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
    CHECK(strstr(editor.message, "wp::set_margin") != NULL);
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
    CHECK(strstr(editor.message, "wp::format_text") != NULL);
    finish(&editor);
}


/* The primitive wp::paragraph: the paragraph, the block, the cursor, undo. */
static void
test_paragraph(void)
{
    struct editor editor;

    start(&editor, "aaa bbb\nccc\nddd\n\neee\nfff\n");
    run(&editor, "wp::set_margin 20");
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
    run(&editor, "wp::set_margin 20");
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
    run(&editor, "wp::set_margin 20");
    run(&editor, "mark 1");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b c\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wp::set_margin 20");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 2");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b\nc\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wp::set_margin 20");
    run(&editor, "mark 4");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a b\nc\nd\n"));
    finish(&editor);
    start(&editor, "a\nb\nc\nd\n");
    run(&editor, "wp::set_margin 20");
    run(&editor, "move_abs 2 1");
    run(&editor, "drop_anchor 2");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "a\nb c\nd\n"));
    finish(&editor);

    /* An empty mark does nothing and goes away. */
    start(&editor, "a\nb\n");
    run(&editor, "wp::set_margin 20");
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
    run(&editor, "wp::set_margin 20");
    run(&editor, "probe::typed_then_paragraph");
    CHECK(buffer_is(&editor, "za b\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "za\nb\n"));
    finish(&editor);
    start(&editor, "a\nb\n");
    run(&editor, "wp::set_margin 20");
    run(&editor, "probe::paragraph_then_typed");
    CHECK(buffer_is(&editor, "a b\nz"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a b\n"));
    finish(&editor);

    /* The justify setting and the line ends are used. */
    start(&editor, "aa bb cc ddd\r\neee\r\n");
    run(&editor, "wp::set_margin 11");
    run(&editor, "wp::set_justify 1");
    run(&editor, "probe::paragraph");
    CHECK(buffer_is(&editor, "aa  bb   cc\r\nddd eee\r\n"));
    finish(&editor);
}


static void
test_center(void)
{
    struct editor editor;

    start(&editor, "a\nabc\n");
    run(&editor, "wp::set_margin 11");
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
        snprintf(command, sizeof command, "wp::set_margin %s", test->margin);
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
        run(&editor, "wp::set_margin 11");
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

    /* The cursor before the anchor: both ends move with the text. */
    {
        struct editor editor;

        start(&editor, "abc\n");
        run(&editor, "wp::set_margin 11");
        run(&editor, "move_abs 1 3");
        run(&editor, "mark 1");
        run(&editor, "move_abs 1 1");
        run(&editor, "probe::center");
        run(&editor, "probe::both_ends");
        CHECK(probe_int(&editor, "b") == 5);
        CHECK(probe_int(&editor, "c") == 7);
        CHECK(cursor_is(&editor, 0, 4));
        finish(&editor);
    }

    /* A mark in another line stays where it is. */
    {
        struct editor editor;

        start(&editor, "xyz\nabc\n");
        run(&editor, "wp::set_margin 11");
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
    run(&editor, "wp::set_margin 10");

    /* Wrap off: the line grows. */
    type_text(&editor, "hello world foo bar");
    CHECK(buffer_is(&editor, "hello world foo bar"));

    finish(&editor);

    start(&editor, "");
    run(&editor, "wp::set_margin 10");
    run(&editor, "wp::set_wrap 1");
    type_text(&editor, "hello world foo bar");
    CHECK(buffer_is(&editor, "hello\nworld foo\nbar"));
    CHECK(cursor_is(&editor, 2, 3));

    /* The key which broke the line is one step of undo. */
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "hello\nworld foo\nb"));
    finish(&editor);

    /* The break when the last character crosses the margin. */
    start(&editor, "");
    run(&editor, "wp::set_margin 10");
    run(&editor, "wp::set_wrap 1");
    type_text(&editor, "hello worl");
    CHECK(buffer_is(&editor, "hello worl"));
    type_text(&editor, "d");
    CHECK(buffer_is(&editor, "hello\nworld"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "hello worl"));
    finish(&editor);

    /* A blank typed past the margin does not break; the next letter does. */
    start(&editor, "");
    run(&editor, "wp::set_margin 5");
    run(&editor, "wp::set_wrap 1");
    type_text(&editor, "abcde ");
    CHECK(buffer_is(&editor, "abcde "));
    type_text(&editor, "f");
    CHECK(buffer_is(&editor, "abcde\nf"));
    finish(&editor);

    /* A word wider than the margin stays whole. */
    start(&editor, "");
    run(&editor, "wp::set_margin 4");
    run(&editor, "wp::set_wrap 1");
    type_text(&editor, "abcdefgh");
    CHECK(buffer_is(&editor, "abcdefgh"));
    finish(&editor);

    /* The indent of the line goes on, UTF-8 counts one column. */
    start(&editor, "");
    run(&editor, "wp::set_margin 8");
    run(&editor, "wp::set_wrap 1");
    type_text(&editor, "  \xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0");
    CHECK(buffer_is(&editor,
                    "  \xc3\xa9\xc3\xa9\xc3\xa9\n  \xc3\xa0\xc3\xa0\xc3\xa0"));
    finish(&editor);

    /* Text typed in the middle of a line is not wrapped. */
    start(&editor, "aaa bbb ccc ddd\n");
    run(&editor, "wp::set_margin 8");
    run(&editor, "wp::set_wrap 1");
    run(&editor, "move_abs 1 2");
    type_text(&editor, "x");
    CHECK(buffer_is(&editor, "axaa bbb ccc ddd\n"));
    finish(&editor);

    /* A blank typed at the end of a line which is too wide does not break
     * it; the next character does. */
    start(&editor, "aaa bbb ccc ddd\n");
    run(&editor, "wp::set_margin 8");
    run(&editor, "wp::set_wrap 1");
    run(&editor, "move_abs 1 16");
    type_text(&editor, " ");
    CHECK(buffer_is(&editor, "aaa bbb ccc ddd \n"));
    type_text(&editor, "e");
    CHECK(buffer_is(&editor, "aaa bbb\nccc ddd\ne\n"));
    finish(&editor);

    /* The key of a command does not type, so it does not wrap: only the
     * macro of a key which types calls wp::typed. */
    start(&editor, "aaa bbb ccc\n");
    run(&editor, "wp::set_margin 8");
    run(&editor, "wp::set_wrap 1");
    run(&editor, "end_of_line");
    editor_key(&editor, "End", "", 0);
    CHECK(buffer_is(&editor, "aaa bbb ccc\n"));
    finish(&editor);
}


/* The commands of the module wp and their keys. */
static void
test_module(void)
{
    struct editor editor;

    start(&editor, "aaa\nbbb\nccc\n");
    run(&editor, "wp::set_margin 20");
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


/* A table of texts to reformat: the text, the margin, whether to justify and
 * the text after.  Each case formats every paragraph of the buffer through
 * the command of the key (a mark of lines over the whole text). */
struct format_case {
    const char *name;
    const char *input;
    int margin;
    int justify;
    const char *expected;
};

static const struct format_case format_cases[] = {
    { "split", "aaa bbb ccc ddd\n", 8, 0, "aaa bbb\nccc ddd\n" },
    { "join", "aaa\nbbb\nccc\n", 20, 0, "aaa bbb ccc\n" },
    { "long word", "short extraordinarily x\n", 10, 0,
      "short\nextraordinarily\nx\n" },
    { "indent kept", "    one two three four five\n", 16, 0,
      "    one two\n    three four\n    five\n" },
    { "hanging indent", "- item one is long\n  continued here\n", 12, 0,
      "- item one\n  is long\n  continued\n  here\n" },
    { "hanging joins", "aaa\n  bbb\n  ccc\n", 40, 0, "aaa bbb ccc\n" },
    { "hanging kept", "- aaa bbb ccc\n  ddd\n", 9, 0,
      "- aaa bbb\n  ccc ddd\n" },
    { "empty line ends", "a b\n\nc d\n", 20, 0, "a b\n\nc d\n" },
    { "blank line ends", "a\n  \nb\n", 20, 0, "a\n  \nb\n" },
    { "indent change starts", "aaa\nbbb\n  ccc\n", 40, 0,
      "aaa bbb\n  ccc\n" },
    { "indent change after hang", "aaa\n  bbb\nddd\n", 40, 0,
      "aaa bbb\nddd\n" },
    { "tab indent", "\tone two three\n", 20, 0, "\tone two\n\tthree\n" },
    { "tabs between words", "a\t\tb\n", 20, 0, "a b\n" },
    { "utf8 columns", "\xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0 "
      "\xc3\xa7\xc3\xa7\xc3\xa7\n", 7, 0,
      "\xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0\n"
      "\xc3\xa7\xc3\xa7\xc3\xa7\n" },
    { "utf8 four byte", "\xf0\x9f\x98\x80\xf0\x9f\x98\x80 b c\n", 3, 0,
      "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\nb c\n" },
    { "invalid byte", "a\xff b\n", 3, 0, "a\xff\nb\n" },
    { "margin two", "ab cd e\n", 2, 0, "ab\ncd\ne\n" },
    { "word wider than margin", "abc d\n", 2, 0, "abc\nd\n" },
    { "fits exactly", "aaaa bbbb\n", 9, 0, "aaaa bbbb\n" },
    { "one short", "aaaa bbbb\n", 8, 0, "aaaa\nbbbb\n" },
    { "indent as wide as margin", "    a b\n", 4, 0, "    a\n    b\n" },
    { "trailing blanks go", "aaa   \nbbb  \n", 20, 0, "aaa bbb\n" },
    { "crlf kept", "a b\r\nc d\r\n", 20, 0, "a b c d\r\n" },
    { "crlf made", "a b c d\r\n", 3, 0, "a b\r\nc d\r\n" },
    { "cr made", "a b c d\r", 3, 0, "a b\rc d\r" },
    { "no final end", "aaa bbb ccc", 7, 0, "aaa bbb\nccc" },
    { "empty", "", 10, 0, "" },
    { "only empty lines", "\n\n", 10, 0, "\n\n" },
    { "second paragraph", "aa bb\n\ncc dd ee\nff\n", 5, 0,
      "aa bb\n\ncc dd\nee ff\n" },
    { "text before and after", "x\n\naaa\nbbb\n\ny\n", 20, 0,
      "x\n\naaa bbb\n\ny\n" },
    { "justify exact", "aaa bbb ccc ddd eee\n", 11, 1,
      "aaa bbb ccc\nddd eee\n" },
    { "justify two words", "aaa bbb ccc ddd eee\n", 10, 1,
      "aaa    bbb\nccc    ddd\neee\n" },
    { "justify even", "aa bb cc dd\n", 10, 1, "aa  bb  cc\ndd\n" },
    { "justify uneven", "aa bb cc ddd\n", 11, 1, "aa  bb   cc\nddd\n" },
    { "justify one word", "aaaaaaaaa bb cc\n", 9, 1, "aaaaaaaaa\nbb cc\n" },
    { "justify indent", "  aa bb cc dd\n", 12, 1, "  aa  bb  cc\n  dd\n" },
    { "justify last line", "aa bb\n", 20, 1, "aa bb\n" },
    { "justify long word", "aaaaaaaaaaaa bb\n", 5, 1, "aaaaaaaaaaaa\nbb\n" },
    { "justify utf8", "\xc3\xa9\xc3\xa9 bb cc\n", 7, 1,
      "\xc3\xa9\xc3\xa9   bb\ncc\n" }
};


/* Replace the text of the buffer and put the cursor at its start. */
static void
reload(struct editor *editor, const char *text)
{
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    view_goto(&editor->view, 0, 0);
}


static void
test_formats(void)
{
    struct editor editor;
    size_t i;

    start(&editor, "");
    for (i = 0; i < sizeof format_cases / sizeof format_cases[0]; i++) {
        const struct format_case *test = &format_cases[i];
        char command[64];

        reload(&editor, test->input);
        snprintf(command, sizeof command, "wp::set_margin %d", test->margin);
        run(&editor, command);
        snprintf(command, sizeof command, "wp::set_justify %d", test->justify);
        run(&editor, command);
        run(&editor, "probe::format_all");
        if (buffer_is(&editor, test->expected) == 0) {
            printf("  case \"%s\"\n", test->name);
        }
        CHECK(buffer_is(&editor, test->expected));
        /* A text which is formatted is not changed by formatting again,
         * except by justification, which is not stable for the last line of
         * a paragraph which was joined. */
        if (test->justify == 0 &&
            strncmp(test->name, "indent change", 13) != 0) {
            unsigned long count = buffer_change_count(editor.buffer);

            run(&editor, "probe::format_all");
            CHECK(buffer_is(&editor, test->expected));
            CHECK(buffer_change_count(editor.buffer) == count);
        }
    }
    finish(&editor);
}


/* The paragraph of each line: the text after the command of the key, run on
 * the line, shows which lines were the paragraph. */
struct bounds_case {
    const char *text;
    int line;
    int result;
    const char *expected;
};

static const struct bounds_case bounds_cases[] = {
    { "a\nb\n\nc\n  d\n  e\nf\n", 1, 1, "a b\n\nc\n  d\n  e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 2, 1, "a b\n\nc\n  d\n  e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 3, 0, "a\nb\n\nc\n  d\n  e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 4, 1, "a\nb\n\nc d e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 5, 1, "a\nb\n\nc d e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 6, 1, "a\nb\n\nc d e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 7, 1, "a\nb\n\nc\n  d\n  e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 8, 0, "a\nb\n\nc\n  d\n  e\nf\n" },
    { "a\nb\n\nc\n  d\n  e\nf\n", 1000, 0, "a\nb\n\nc\n  d\n  e\nf\n" },
    /* Lines which differ in indent are paragraphs of their own, also when
     * they are in a run without an empty line. */
    { "    a\nb\nc\n    d\n", 1, 1, "    a b c\n    d\n" },
    { "    a\nb\nc\n    d\n", 3, 1, "    a b c\n    d\n" },
    { "    a\nb\nc\n    d\n", 4, 1, "    a\nb\nc\n    d\n" },
    /* The first line of a paragraph does not take the lines above it. */
    { "x\n  y\n  z\nw\n", 2, 1, "x y z\nw\n" },
    { "x\n  y\n  z\nw\n", 4, 1, "x\n  y\n  z\nw\n" }
};


static void
test_bounds(void)
{
    struct editor editor;
    size_t i;

    start(&editor, "");
    for (i = 0; i < sizeof bounds_cases / sizeof bounds_cases[0]; i++) {
        const struct bounds_case *test = &bounds_cases[i];
        char command[64];

        reload(&editor, test->text);
        run(&editor, "wp::set_margin 20");
        snprintf(command, sizeof command, "move_abs %d 1", test->line);
        run(&editor, command);
        run(&editor, "probe::paragraph");
        if (probe_int(&editor, "a") != test->result ||
            buffer_is(&editor, test->expected) == 0) {
            printf("  bounds case %zu\n", i);
        }
        CHECK(probe_int(&editor, "a") == test->result);
        CHECK(buffer_is(&editor, test->expected));
    }
    finish(&editor);
}


/* Reformat the lines first to last (a mark of lines) of a text. */
static void
block(struct editor *editor, int first, int last)
{
    char command[64];

    snprintf(command, sizeof command, "probe::block %d %d", first, last);
    run(editor, command);
}


static void
test_blocks(void)
{
    struct editor editor;

    /* Only the lines of the range are used: a paragraph does not reach out
     * of it. */
    start(&editor, "a\nb\n\nc\nd\ne\n");
    run(&editor, "wp::set_margin 20");
    block(&editor, 1, 2);
    CHECK(buffer_is(&editor, "a b\n\nc\nd\ne\n"));
    CHECK(cursor_is(&editor, 1, 0));
    block(&editor, 3, 4);
    CHECK(buffer_is(&editor, "a b\n\nc d\ne\n"));

    /* The range may be beyond the end: it is cut. */
    block(&editor, 1, 100);
    CHECK(buffer_is(&editor, "a b\n\nc d e\n"));
    finish(&editor);

    /* A range with several paragraphs, and lines which grow. */
    start(&editor, "aaa bbb ccc\n\nddd eee fff\nggg\n");
    run(&editor, "wp::set_margin 7");
    block(&editor, 1, 4);
    CHECK(buffer_is(&editor, "aaa bbb\nccc\n\nddd eee\nfff ggg\n"));
    CHECK(cursor_is(&editor, 5, 0));
    finish(&editor);

    /* A range which ends at the first line of a paragraph does not take the
     * lines after it. */
    start(&editor, "a\nb\nc\n");
    run(&editor, "wp::set_margin 20");
    block(&editor, 1, 1);
    CHECK(buffer_is(&editor, "a\nb\nc\n"));
    block(&editor, 2, 2);
    CHECK(buffer_is(&editor, "a\nb\nc\n"));
    finish(&editor);

    /* The command of an empty line does nothing. */
    start(&editor, "aaa bbb\nccc\n\nddd\n");
    run(&editor, "wp::set_margin 20");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::paragraph");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, "aaa bbb\nccc\n\nddd\n"));
    finish(&editor);
}


/* A text which is formatted is not touched: the buffer does not change. */
static void
test_no_change(void)
{
    struct editor editor;
    unsigned long count;

    start(&editor, "aaa bbb\nccc\n\nddd\n");
    count = buffer_change_count(editor.buffer);
    run(&editor, "wp::set_margin 7");
    run(&editor, "probe::format_all");
    CHECK(buffer_change_count(editor.buffer) == count);
    run(&editor, "wp::set_margin 20");
    run(&editor, "move_abs 3 1");
    run(&editor, "probe::center");
    CHECK(buffer_change_count(editor.buffer) == count);
    run(&editor, "wp::set_margin 11");
    run(&editor, "probe::format_all");
    CHECK(buffer_change_count(editor.buffer) != count);
    finish(&editor);
}


struct center_case {
    const char *input;
    int margin;
    const char *expected;
};

static const struct center_case center_cases[] = {
    { "abc\n", 11, "    abc\n" },
    { "abcd\n", 11, "   abcd\n" },
    { "  abc  \n", 11, "    abc\n" },
    { "\t abc\t\n", 11, "    abc\n" },
    { "    abc\n", 11, "    abc\n" },
    { "abcdefghijkl\n", 11, "abcdefghijkl\n" },
    { "abcdefghijk\n", 11, "abcdefghijk\n" },
    { "abcdefghij\n", 11, "abcdefghij\n" },
    { "  abcdefghijkl  \n", 11, "abcdefghijkl\n" },
    { "   \n", 11, "\n" },
    { "\n", 11, "\n" },
    { "a b  c\n", 12, "   a b  c\n" },
    { "\xc3\xa9\xc3\xa9\n", 6, "  \xc3\xa9\xc3\xa9\n" },
    { "x\r\n", 5, "  x\r\n" },
    { "x", 5, "  x" },
    { "a\n", 2, "a\n" },
    { "\xe4\xb8\x96\n", 10, "    \xe4\xb8\x96\n" }
};


static void
test_center_table(void)
{
    struct editor editor;
    size_t i;

    for (i = 0; i < sizeof center_cases / sizeof center_cases[0]; i++) {
        const struct center_case *test = &center_cases[i];
        char command[64];

        start(&editor, test->input);
        snprintf(command, sizeof command, "wp::set_margin %d", test->margin);
        run(&editor, command);
        run(&editor, "probe::center");
        if (buffer_is(&editor, test->expected) == 0) {
            printf("  center case %zu\n", i);
        }
        CHECK(buffer_is(&editor, test->expected));
        finish(&editor);
    }

    /* Only the line is changed. */
    start(&editor, "a\nb\nc\n");
    run(&editor, "wp::set_margin 5");
    run(&editor, "move_abs 2 1");
    run(&editor, "probe::center");
    CHECK(buffer_is(&editor, "a\n  b\nc\n"));
    finish(&editor);
}


/* Centering between a left margin and the right margin. */
static void
test_center_between(void)
{
    struct editor editor;

    start(&editor, "");

    /* Left zero is the plain centering; the space is the columns 11 to 40, so
     * "abc" goes to the offset 10 + (30 - 3) / 2 = 23. */
    run(&editor, "probe::centered \"abc\" 10 40");
    CHECK_TEXT(probe_string(&editor, "text"),
               "                       abc");
    run(&editor, "probe::centered \"abc\" 0 40");
    CHECK_TEXT(probe_string(&editor, "text"), "                  abc");

    /* A line as wide as the space or wider has no indent; a left margin
     * which is not before the right margin is no margin. */
    run(&editor, "probe::centered \"   abcdefghijklmnopqrstuvwxyzabcd   \" "
        "10 40");
    CHECK_TEXT(probe_string(&editor, "text"), "abcdefghijklmnopqrstuvwxyzabcd");
    run(&editor, "probe::centered \"abcdefghijklmnopqrstuvwxyzabc\" 10 40");
    CHECK_TEXT(probe_string(&editor, "text"),
               "          abcdefghijklmnopqrstuvwxyzabc");
    run(&editor, "probe::centered \"ab\" 40 40");
    CHECK_TEXT(probe_string(&editor, "text"), "ab");
    run(&editor, "probe::centered \"ab\" 50 40");
    CHECK_TEXT(probe_string(&editor, "text"), "ab");
    CHECK(editor_command(&editor, "probe::centered \"ab\" 10 1") != 0);
    CHECK(strstr(editor.message, "wp::center_text") != NULL);

    /* An empty line stays empty. */
    run(&editor, "probe::centered \"\" 10 40");
    CHECK_TEXT(probe_string(&editor, "text"), "");
    finish(&editor);
}


struct break_case {
    const char *input;
    int margin;
    int breaks;
    const char *expected;
};

static const struct break_case break_cases[] = {
    { "aaa bbb ccc\n", 7, 1, "aaa bbb\nccc\n" },
    { "aaa bbb ccc\n", 11, 0, "aaa bbb ccc\n" },
    { "aaa bbb ccc\n", 10, 1, "aaa bbb\nccc\n" },
    { "aaa bbb ccc", 7, 1, "aaa bbb\nccc" },
    { "    aaa bbb ccc\n", 9, 2, "    aaa\n    bbb\n    ccc\n" },
    { "abcdefghijk\n", 5, 0, "abcdefghijk\n" },
    { "abcdefghijk l\n", 5, 1, "abcdefghijk\nl\n" },
    { "aaa   bbb ccc\n", 7, 1, "aaa\nbbb ccc\n" },
    { "aaa bbb    ccc\n", 8, 1, "aaa bbb\nccc\n" },
    { "aaa\tbbb\n", 7, 1, "aaa\nbbb\n" },
    { "\taaa bbb\n", 11, 1, "\taaa\n\tbbb\n" },
    { "aaa bbb \n", 7, 0, "aaa bbb \n" },
    { "aaa bbb  x\r\n", 8, 1, "aaa bbb\r\nx\r\n" },
    { "\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0 cc\n", 5, 1,
      "\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\ncc\n" },
    { "aaaaaaaaa b c d e\n", 5, 2, "aaaaaaaaa\nb c d\ne\n" },
    { "   \n", 2, 0, "   \n" }
};


/* The break of a line which was just typed (the macro of a key which types
 * calls wp::typed after the character); here the cursor is put at the end of
 * the line instead. */
static void
test_break(void)
{
    size_t i;

    for (i = 0; i < sizeof break_cases / sizeof break_cases[0]; i++) {
        const struct break_case *test = &break_cases[i];
        struct editor editor;
        char command[64];

        start(&editor, test->input);
        snprintf(command, sizeof command, "wp::set_margin %d", test->margin);
        run(&editor, command);
        run(&editor, "wp::set_wrap 1");
        run(&editor, "move_abs 1 1000");
        run(&editor, "end_of_line");
        run(&editor, "probe::typed");
        if (probe_int(&editor, "a") != test->breaks ||
            buffer_is(&editor, test->expected) == 0) {
            printf("  break case %zu: %" PRId64 " breaks\n", i,
                   probe_int(&editor, "a"));
        }
        CHECK(probe_int(&editor, "a") == test->breaks);
        CHECK(buffer_is(&editor, test->expected));
        CHECK(test->breaks != 0 || editor.view.line == 0);
        finish(&editor);
    }
}


/* A generator of numbers which does not change from run to run. */
static uint32_t seed = 12345;

static uint32_t
next_random(void)
{
    seed = seed * 1103515245u + 12345u;

    return (seed >> 8) & 0xffffu;
}


/* A made up text: words of one to twelve letters (some are UTF-8), blanks of
 * one to three characters, some tabs, line breaks, and empty lines. */
static char *
make_text(size_t words)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz";
    size_t size = words * 20 + 16;
    char *text = malloc(size);
    size_t at = 0;
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    for (i = 0; i < words; i++) {
        uint32_t length = 1 + next_random() % 12;
        uint32_t k;
        uint32_t pick = next_random() % 10;

        for (k = 0; k < length; k++) {
            if (next_random() % 7 == 0) {
                memcpy(text + at, "\xc3\xa9", 2);
                at += 2;
            } else {
                text[at++] = letters[next_random() % 26];
            }
        }
        if (pick == 0) {
            text[at++] = '\n';
            text[at++] = '\n';
        } else if (pick < 3) {
            text[at++] = '\n';
        } else if (pick == 3) {
            text[at++] = '\t';
        } else {
            text[at++] = ' ';
        }
    }
    text[at] = '\0';

    return text;
}


/* The width of the text of a line which has no tab, in characters. */
static size_t
width_of(const char *text, size_t length)
{
    size_t width = 0;
    size_t offset = 0;

    while (offset < length) {
        offset += buffer_char_length(text, length, offset);
        width++;
    }

    return width;
}


/* The words of a text, joined by single spaces, which is what formatting must
 * keep (the empty lines are kept by the paragraphs). */
static char *
squeeze(const char *text)
{
    size_t length = strlen(text);
    char *out = malloc(length + 1);
    size_t at = 0;
    size_t i;
    int pending = 0;

    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i < length; i++) {
        if (text[i] == ' ' || text[i] == '\t' || text[i] == '\n') {
            pending = at > 0;
        } else {
            if (pending != 0) {
                out[at++] = ' ';
                pending = 0;
            }
            out[at++] = text[i];
        }
    }
    out[at] = '\0';

    return out;
}


/* The text of the buffer as a string which the caller frees. */
static char *
buffer_string(const struct editor *editor)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor->buffer, &length);
    char *text;

    if (bytes == NULL) {
        return calloc(1, 1);
    }
    text = realloc(bytes, length + 1);
    if (text == NULL) {
        free(bytes);

        return NULL;
    }
    text[length] = '\0';

    return text;
}


static void
test_generated(void)
{
    static const int64_t margins[] = { 2, 3, 8, 20, 40, 79 };
    struct editor editor;
    size_t m;
    int round;

    start(&editor, "");
    for (round = 0; round < 6; round++) {
        char *text = make_text(400);

        CHECK(text != NULL);
        if (text == NULL) {
            return;
        }
        for (m = 0; m < sizeof margins / sizeof margins[0]; m++) {
            int justify;

            for (justify = 0; justify < 2; justify++) {
                char command[64];
                char *out;
                char *words_in = squeeze(text);
                char *words_out;
                const char *line;
                int bad_width = 0;

                reload(&editor, text);
                snprintf(command, sizeof command, "wp::set_margin %d",
                         conv_int(margins[m]));
                run(&editor, command);
                snprintf(command, sizeof command, "wp::set_justify %d",
                         justify);
                run(&editor, command);
                run(&editor, "probe::format_all");
                out = buffer_string(&editor);
                words_out = squeeze(out);
                CHECK(words_in != NULL && words_out != NULL);
                if (words_in != NULL && words_out != NULL) {
                    CHECK_TEXT(words_out, words_in);
                }

                /* No line is wider than the margin unless it is one word. */
                line = out;
                while (*line != '\0') {
                    size_t n = strcspn(line, "\n");

                    if (width_of(line, n) > conv_size(margins[m]) &&
                        memchr(line, ' ', n) != NULL &&
                        line[0] != ' ' && line[0] != '\t') {
                        bad_width++;
                    }
                    line += line[n] == '\0' ? n : n + 1;
                }
                CHECK(bad_width == 0);
                if (justify == 0) {
                    run(&editor, "probe::format_all");
                    CHECK(buffer_is(&editor, out));
                }
                free(words_in);
                free(words_out);
                free(out);
            }
        }
        free(text);
    }
    finish(&editor);
}


/* A paragraph of three hundred thousand words takes a moment, not a minute. */
static void
test_big(void)
{
    size_t words = 300000;
    size_t size = words * 4 + 1;
    char *text = malloc(size);
    struct editor editor;
    size_t i;
    size_t lines = 0;
    char *out;
    struct macro_limits limits;

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    for (i = 0; i < words; i++) {
        memcpy(text + i * 4, "ab  ", 4);
    }
    text[size - 1] = '\0';
    start(&editor, "");
    reload(&editor, text);
    macro_limits_default(&limits);
    limits.max_run_ms = 600000;
    macro_set_limits(editor.engine, &limits);
    run(&editor, "wp::set_margin 70");
    run(&editor, "probe::format_all");
    out = buffer_string(&editor);
    CHECK(out != NULL);
    if (out != NULL) {
        for (i = 0; out[i] != '\0'; i++) {
            if (out[i] == '\n') {
                lines++;
            }
        }
        CHECK(lines == 13043);
    }
    free(out);
    free(text);
    finish(&editor);
}


/* The margin counts columns: a wide character is two, a combining mark
 * none. */
static void
test_wide_words(void)
{
    struct editor editor;

    start(&editor, "\xe4\xb8\x96\xe4\xb8\x96 ab cd\n");
    run(&editor, "wp::set_margin 6");
    run(&editor, "probe::format_all");
    CHECK(buffer_is(&editor, "\xe4\xb8\x96\xe4\xb8\x96\nab cd\n"));
    finish(&editor);

    start(&editor, "e\xcc\x81" "e\xcc\x81 ab cd\n");
    run(&editor, "wp::set_margin 5");
    run(&editor, "probe::format_all");
    CHECK(buffer_is(&editor, "e\xcc\x81" "e\xcc\x81 ab\ncd\n"));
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


/* The answer which the hook of the prompt gives (NULL: cancelled). */
static const char *prompt_text;


static int
prompt_hook(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(prompt);
    LMSB_UNUSED(initial);
    if (prompt_text == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_text);

    return 0;
}


/*
 * Item C212: the margin key with an answer, a text with a tab in its indent
 * (the tab stops of a text which is not in a buffer are every 8 columns), a
 * mark on an empty buffer, and a line which is not in the buffer.
 */
static void
test_edges(void)
{
    struct editor editor;

    start(&editor, "some text\n");
    editor_set_hooks(&editor, NULL, NULL, prompt_hook);
    prompt_text = "33";
    press_alt(&editor, "Alt-r");
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 33);
    CHECK(strstr(editor.message, "Right margin is column 33.") != NULL);
    prompt_text = NULL;
    press_alt(&editor, "Alt-r");
    run(&editor, "probe::margin");
    CHECK(probe_int(&editor, "a") == 33);
    CHECK(editor.message_is_error != 0);
    finish(&editor);

    /* A tab in the indent counts to the next stop, a blank after it counts
     * one more. */
    start(&editor, "");
    run(&editor, "probe::formatted_tab");
    CHECK_TEXT(probe_string(&editor, "text"), "\tone two\n\tthree\n");
    run(&editor, "probe::formatted_tab_blank");
    CHECK_TEXT(probe_string(&editor, "text"),
               "\t one two\n\t three four\n");
    finish(&editor);

    /* A mark on a buffer with no line: the lines are not in the buffer. */
    start(&editor, "");
    CHECK(editor_command(&editor, "probe::mark_all") != 0);
    CHECK(strstr(editor.message, "the lines are not in the buffer") != NULL);
    finish(&editor);

    /* The line of the cursor on a buffer with no line is empty. */
    start(&editor, "");
    run(&editor, "probe::center");
    CHECK(probe_int(&editor, "a") == 0);
    CHECK(buffer_is(&editor, ""));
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
    test_formats();
    test_bounds();
    test_blocks();
    test_no_change();
    test_paragraph();
    test_center();
    test_center_table();
    test_center_between();
    test_break();
    test_generated();
    test_big();
    test_wide_words();
    test_center_cursor();
    test_center_mark();
    test_typing();
    test_module();
    test_copyright();
    test_edges();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_wp: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_wp: all checks passed\n");

    return 0;
}
