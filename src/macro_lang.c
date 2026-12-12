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
 * The primitives for languages.  See macro_lang.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_lang.h"

#include "files.h"
#include "highlight.h"
#include "bufferlist.h"
#include "lang.h"
#include "langreg.h"
#include "macro_config.h"
#include "macro_core.h"
#include "conv.h"
#include "unused.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LANG_DIRS 16
#define LANG_PLAIN "text"

struct macro_lang {
    struct lang_set set;
    char dirs[LANG_DIRS][PATH_MAX];
    size_t dir_count;
    int scanned;
    const struct language *current;
    const struct buffer *buffer;
    char path[PATH_MAX];
    int detected;
    int explicit_choice;
    enum lang_source source;    /* The rule which gave the language. */
    struct macro_engine *engine;    /* For the hook; may be NULL. */
    int hook_running;
    size_t opened;              /* How many files were set up. */
    char notes[512];            /* What is wrong in the configuration. */
    struct lang_an an;
};


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* The state of the primitives; made on the first use. */
static struct macro_lang *
state_of(struct macro_editor *editor)
{
    if (editor->lang == NULL) {
        struct macro_lang *state = calloc(1, sizeof *state);

        if (state == NULL) {
            return NULL;
        }
        lang_set_init(&state->set);
        lang_an_init(&state->an);
        editor->lang = state;
    }

    return editor->lang;
}


void
macro_lang_set_dirs(struct macro_editor *editor, char dirs[][PATH_MAX],
                    size_t count)
{
    struct macro_lang *state = state_of(editor);
    size_t i;

    if (state == NULL) {
        return;
    }
    state->dir_count = count < LANG_DIRS ? count : LANG_DIRS;
    for (i = 0; i < state->dir_count; i++) {
        snprintf(state->dirs[i], PATH_MAX, "%s", dirs[i]);
    }
    lang_set_free(&state->set);
    lang_set_init(&state->set);
    state->scanned = 0;
    state->current = NULL;
    state->detected = 0;
    state->explicit_choice = 0;
    state->buffer = NULL;
    lang_an_free(&state->an);
}


void
macro_lang_release(struct macro_editor *editor)
{
    struct macro_lang *state = editor->lang;

    if (state == NULL) {
        return;
    }
    lang_set_free(&state->set);
    lang_an_free(&state->an);
    free(state);
    editor->lang = NULL;
}


/* The value of a key of the configuration, for the registry. */
static const char *
config_lookup(void *context, const char *key)
{
    const struct session_env *env = macro_config_attached();

    LMSB_UNUSED(context);

    return env != NULL ? config_get(&env->config, key) : NULL;
}


/* Read the data files of the directories once, and apply the parameters
 * which the configuration gives to the languages (lang::NAME::PARAMETER). */
static void
scan_dirs(struct macro_lang *state)
{
    size_t i;

    if (state->scanned != 0) {
        return;
    }
    state->scanned = 1;
    for (i = 0; i < state->dir_count; i++) {
        char dir[PATH_MAX + 8];

        snprintf(dir, sizeof dir, "%s/lang", state->dirs[i]);
        lang_set_scan(&state->set, dir);
    }
    snprintf(state->notes, sizeof state->notes, "%s", state->set.errors);
    lang_apply_config(&state->set, config_lookup, NULL, state->notes,
                             sizeof state->notes);
}


const struct lang_set *
macro_lang_languages(struct macro_editor *editor)
{
    struct macro_lang *state = state_of(editor);

    if (state == NULL) {
        return NULL;
    }
    scan_dirs(state);

    return &state->set;
}


/* The language of the buffer: the one chosen with set_language, or the one
 * of the name of the file (else plain text, if there is such a language).
 * A new language gives the buffer its tab stops. */
static const struct language *
current_language(struct macro_editor *editor, struct macro_lang *state)
{
    struct buffer *buffer = editor->view->buffer;
    const char *path = editor->file != NULL && editor->file->path != NULL ?
        editor->file->path : "";

    scan_dirs(state);
    if (state->buffer != buffer) {
        state->buffer = buffer;
        state->explicit_choice = 0;
        state->current = NULL;
        state->detected = 0;
    }
    if (state->explicit_choice != 0) {
        return state->current;
    }
    if (state->detected == 0 || strcmp(path, state->path) != 0) {
        const struct language *found;

        found = lang_registry_detect(&state->set, path, buffer,
                                     config_lookup, NULL, &state->source);
        if (found == NULL) {
            found = lang_set_find(&state->set, LANG_PLAIN);
            state->source = found != NULL ? LANG_SOURCE_DEFAULT :
                LANG_SOURCE_NONE;
        }
        snprintf(state->path, sizeof state->path, "%s", path);
        state->detected = 1;
        if (found != state->current && found != NULL) {
            lang_apply_tabs(found, buffer);
            if (editor->core != NULL) {
                macro_core_fire(editor->core, EV_LANGUAGE_SET, "is",
                                conv_long(macro_core_buffer_id(editor)),
                                found->name);
            }
        }
        state->current = found;
    }

    return state->current;
}


/* The language and the analysis of the buffer; NULL without a language. */
static const struct language *
bind(struct macro_call *call, struct macro_lang **state_out)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state = state_of(editor);
    const struct language *lang;

    *state_out = state;
    if (state == NULL) {
        return NULL;
    }
    lang = current_language(editor, state);
    if (lang != NULL) {
        lang_an_bind(&state->an, lang, editor->view->buffer);
    }

    return lang;
}


struct lang_an *
macro_lang_analysis(struct macro_editor *editor)
{
    struct macro_lang *state = state_of(editor);
    const struct language *lang;

    if (state == NULL) {
        return NULL;
    }
    lang = current_language(editor, state);
    if (lang == NULL) {
        return NULL;
    }
    lang_an_bind(&state->an, lang, editor->view->buffer);

    return &state->an;
}


/* Whether the hook can be run: its module is loaded when it is not yet, and
 * the macro must exist.  A note says what is wrong. */
static int
hook_exists(struct macro_lang *state, const struct language *lang)
{
    char name[128];
    char file[160];
    size_t length = strcspn(lang->hook, " ");
    const char *colons = strstr(lang->hook, "::");

    if (length >= sizeof name) {
        length = sizeof name - 1;
    }
    memcpy(name, lang->hook, length);
    name[length] = '\0';
    if (macro_exists(state->engine, name) == 0 && colons != NULL &&
        conv_size(colons - lang->hook) < length) {
        struct macro_error error;
        size_t module = conv_size(colons - lang->hook);

        snprintf(file, sizeof file, "%.*s.cb", conv_uint_to_int(module),
                 lang->hook);
        memset(&error, 0, sizeof error);
        macro_load_file(state->engine, file, &error);
    }
    if (macro_exists(state->engine, name) == 0) {
        snprintf(state->notes, sizeof state->notes,
                 "The hook %s of %s does not exist.\n", lang->hook,
                 lang->name);

        return 0;
    }

    return 1;
}


/* Run the hook of the language, which is a command of the macro language;
 * the event ("first", "new", "existing" or "reapply") is added as its last
 * argument.  It runs once at a time (the hook may open files).  A failure is
 * kept as a note, so that language_notes tells it. */
static void
run_hook(struct macro_lang *state, const struct language *lang,
         const char *event)
{
    struct macro_value result;
    struct macro_error error;
    char command[256];

    if (lang == NULL || lang->hook == NULL || state->engine == NULL ||
        state->hook_running != 0) {
        return;
    }
    if (hook_exists(state, lang) == 0) {
        return;
    }
    state->hook_running = 1;
    memset(&result, 0, sizeof result);
    memset(&error, 0, sizeof error);
    snprintf(command, sizeof command, "%s %s", lang->hook, event);
    if (macro_execute_in(state->engine, NULL, command, &result,
                         &error) != 0) {
        char detail[300];

        macro_error_format(&error, detail, sizeof detail);
        snprintf(state->notes, sizeof state->notes,
                 "The hook %s of %s failed: %s\n", lang->hook, lang->name,
                 detail);
    }
    macro_value_clear(&result);
    state->hook_running = 0;
}


void
macro_lang_file_opened(struct macro_editor *editor)
{
    struct macro_lang *state = editor->lang;
    const char *event;

    /* There is no state before the directories of the languages were made
     * known (macro_lang_set_dirs), and then there is no language to find. */
    if (state == NULL || editor->view == NULL) {
        return;
    }

    /* The name of the new file decides, unless a language was chosen (as
     * for editor_open, a chosen language stays), and the tab stops of its
     * language are set even when the language is the same as the one
     * before. */
    if (state->explicit_choice != 0 && state->buffer == editor->view->buffer) {
        return;
    }
    state->detected = 0;
    state->current = NULL;
    current_language(editor, state);
    event = state->opened == 0 ? "first" :
        editor->file != NULL && editor->file->path != NULL &&
        access(editor->file->path, F_OK) == 0 ? "existing" : "new";
    state->opened++;
    run_hook(state, state->current, event);
}


void
macro_lang_attach(struct macro_editor *editor, struct macro_engine *engine)
{
    struct macro_lang *state = state_of(editor);

    if (state != NULL) {
        state->engine = engine;
    }
}


void
macro_lang_before_save(struct macro_editor *editor, struct file *file)
{
    struct macro_lang *state = editor->lang;
    const struct language *lang = NULL;

    if (state == NULL || file == NULL || file->buffer == NULL) {
        return;
    }
    scan_dirs(state);
    if (state->buffer == file->buffer && state->current != NULL) {
        lang = state->current;
    } else {
        lang = lang_registry_detect(&state->set, file->path, file->buffer,
                                    config_lookup, NULL, NULL);
    }
    if (lang != NULL && lang->trim_on_save != 0) {
        lang_trim_trailing(lang, file->buffer);
    }
}


/* A number of the macro language which counts from one, as one which counts
 * from zero. */
static size_t
from_one(int64_t value)
{
    return conv_size(value - 1);
}


static int64_t
to_one(size_t value)
{
    if (value >= INT64_MAX - 1) {
        return INT64_MAX;
    }

    return conv_i64(value) + 1;
}


static int64_t
to_int(size_t value)
{
    return conv_i64(value);
}


/* The width of the white space which starts a line. */
static size_t
current_indent(const struct buffer *buffer, size_t line)
{
    size_t length;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t i = 0;

    if (text == NULL) {
        return 0;
    }
    while (i < length && (text[i] == ' ' || text[i] == '\t')) {
        i++;
    }

    return buffer_column_of_offset(buffer, line, i);
}


/* Give a line the indent; when it is the cursor line, keep the cursor on its
 * text (a cursor inside the white space goes to the start of the text). */
static int
indent_line_to(struct macro_editor *editor, const struct language *lang,
               size_t line, size_t width)
{
    struct view *view = editor->view;
    size_t old = current_indent(view->buffer, line);
    size_t column = view->column;
    int rc = lang_set_line_indent(view->buffer, lang, line, width);

    /* Only white space changed, so what the analysis knows stays good. */
    lang_an_resync(&editor->lang->an);
    if (rc != 0 || view->line != line) {
        return rc;
    }
    if (column >= old) {
        column = column - old + width;
    } else {
        column = width;
    }
    view_goto(view, line, column);

    return 0;
}


static int
prim_language_for_extension(struct macro_call *call)
{
    struct macro_lang *state = state_of(editor_of(call));
    const char *name = macro_arg_string(call, 0);
    char file[PATH_MAX];
    const struct language *lang;

    if (state == NULL) {
        return macro_return_string(call, "");
    }
    scan_dirs(state);
    if (strchr(name, '.') == NULL) {
        snprintf(file, sizeof file, "x.%s", name);
    } else {
        snprintf(file, sizeof file, "%s", name);
    }
    lang = lang_set_for_file(&state->set, file);

    return macro_return_string(call, lang != NULL ? lang->name : "");
}


static int
prim_set_language(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state = state_of(editor);
    const char *name = macro_arg_string(call, 0);
    const struct language *lang;

    if (state == NULL) {
        return macro_return_bool(call, false);
    }
    scan_dirs(state);
    if (editor->highlight != NULL && editor->buffers != NULL &&
        (name[0] == '\0' || lang_set_find_name(&state->set, name) != NULL)) {
        const struct language *named = lang_set_find_name(&state->set, name);

        highlight_choose(editor->highlight, editor->buffers->active,
                         named != NULL ? named->name : name);
    }
    if (name[0] == '\0') {
        state->explicit_choice = 0;
        state->detected = 0;
        state->buffer = editor->view->buffer;
        state->current = NULL;
        current_language(editor, state);

        return macro_return_bool(call, state->current != NULL);
    }
    lang = lang_set_find_name(&state->set, name);
    if (lang == NULL) {
        return macro_return_bool(call, false);
    }
    state->buffer = editor->view->buffer;
    state->current = lang;
    state->explicit_choice = 1;
    state->source = LANG_SOURCE_CHOSEN;
    lang_apply_tabs(lang, editor->view->buffer);
    if (editor->core != NULL) {
        macro_core_fire(editor->core, EV_LANGUAGE_SET, "is",
                        conv_long(macro_core_buffer_id(editor)), lang->name);
    }

    return macro_return_bool(call, true);
}


static int
prim_inq_language(struct macro_call *call)
{
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);

    return macro_return_string(call, lang != NULL ? lang->name : "");
}


static int
prim_language_names(struct macro_call *call)
{
    struct macro_lang *state = state_of(editor_of(call));
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (state != NULL) {
        scan_dirs(state);
        for (i = 0; i < state->set.count; i++) {
            struct macro_value item;

            memset(&item, 0, sizeof item);
            if (macro_value_set_string(&item, state->set.items[i]->name) !=
                0 || macro_list_append(list.list, &item) != 0) {
                macro_value_clear(&item);
                macro_value_clear(&list);

                return macro_fail(call, "out of memory");
            }
            macro_value_clear(&item);
        }
    }
    rc = macro_out_value(call, 0, &list);
    if (rc == 0) {
        rc = macro_return_int(call, to_int(list.list->count));
    }
    macro_value_clear(&list);

    return rc;
}


/*
 * inq_macro_dirs (list): the directories of the macro path, in the order in
 * which a data file is looked for.  Returns how many there are.
 */
static int
prim_inq_macro_dirs(struct macro_call *call)
{
    struct macro_lang *state = state_of(editor_of(call));
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; state != NULL && i < state->dir_count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, state->dirs[i]) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
        macro_value_clear(&item);
    }
    rc = macro_out_value(call, 0, &list);
    if (rc == 0) {
        rc = macro_return_int(call, to_int(list.list->count));
    }
    macro_value_clear(&list);

    return rc;
}


/* The words of a list, as one string with blanks between. */
static void
join_words(const struct lang_words *words, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    out[0] = '\0';
    for (i = 0; i < words->count; i++) {
        int n = snprintf(out + used, size - used, "%s%s", i > 0 ? " " : "",
                         words->items[i]);

        if (n < 0 || conv_size(n) >= size - used) {
            break;
        }
        used += conv_size(n);
    }
}


/* Whether two template names are the same, ignoring the case of letters when
 * the language does not tell them apart. */
static int
same_name(const struct language *lang, const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        int x = conv_uchar(*a);
        int y = conv_uchar(*b);

        if (lang->case_sensitive == 0) {
            x = tolower(x);
            y = tolower(y);
        }
        if (x != y) {
            return 0;
        }
        a++;
        b++;
    }

    return *a == *b;
}


/*
 * The lines of the template of the given name of a language, with the brace
 * style applied, as one string with a line feed between the lines.  The
 * string is empty when the language has no such template.  The caller frees
 * it; NULL means that there was no memory.
 */
static char *
template_text(const struct language *lang, const char *name)
{
    size_t size = LANG_BRACE_LINES * (LANG_BRACE_LINE_WIDTH + 1) + 1;
    char *text = malloc(size);
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    text[0] = '\0';
    for (i = 0; i < lang->template_count; i++) {
        if (same_name(lang, lang->templates[i].name, name) != 0) {
            struct lang_brace_lines braced;
            size_t k;

            lang_brace_apply(lang->brace_style, lang->templates[i].lines,
                             lang->templates[i].count, &braced);
            for (k = 0; k < braced.count; k++) {
                size_t used = strlen(text);

                snprintf(text + used, size - used, "%s%s", k > 0 ? "\n" : "",
                         braced.line[k]);
            }
            break;
        }
    }

    return text;
}


/* language_setting (name, key): a value from the data of a language, as a
 * string.  An empty name is the language of the buffer. */
static int
prim_language_setting(struct macro_call *call)
{
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    const char *name = macro_arg_string(call, 0);
    const char *key = macro_arg_string(call, 1);
    char text[512];

    if (state != NULL && name[0] != '\0') {
        scan_dirs(state);
        lang = lang_set_find(&state->set, name);
    }
    text[0] = '\0';
    if (lang == NULL) {
        return macro_return_string(call, "");
    }
    if (strncmp(key, "template-lines-", 15) == 0) {
        char *lines = template_text(lang, key + 15);
        int rc;

        if (lines == NULL) {
            return macro_fail(call, "out of memory");
        }
        rc = macro_return_string(call, lines);
        free(lines);

        return rc;
    }
    if (lang_param_get(lang, key, text, sizeof text) != 0) {
        return macro_return_string(call, text);
    }
    if (strcmp(key, "name") == 0) {
        snprintf(text, sizeof text, "%s", lang->name);
    } else if (strcmp(key, "patterns") == 0) {
        join_words(&lang->patterns, text, sizeof text);
    } else if (strcmp(key, "interpreters") == 0) {
        join_words(&lang->interpreters, text, sizeof text);
    } else if (strcmp(key, "aliases") == 0) {
        join_words(&lang->aliases, text, sizeof text);
    } else if (strcmp(key, "filenames") == 0) {
        join_words(&lang->filenames, text, sizeof text);
    } else if (strcmp(key, "source") == 0 && state != NULL) {
        snprintf(text, sizeof text, "%s", lang_source_name(state->source));
    } else if (strcmp(key, "block-comment") == 0 &&
               lang->block_comment_count > 0) {
        snprintf(text, sizeof text, "%s %s", lang->block_comments[0].open,
                 lang->block_comments[0].close);
    } else if (strcmp(key, "title") == 0) {
        snprintf(text, sizeof text, "%s",
                 lang->title != NULL ? lang->title : lang->name);
    } else if (strcmp(key, "tabs") == 0) {
        snprintf(text, sizeof text, "%lu", lang->tabs);
    } else if (strcmp(key, "use-tabs") == 0) {
        snprintf(text, sizeof text, "%s",
                 lang->use_tabs != 0 ? "true" : "false");
    } else if (strcmp(key, "indent-mode") == 0) {
        snprintf(text, sizeof text, "%s",
                 lang->indent_mode == LANG_INDENT_SMART ? "smart" :
                 lang->indent_mode == LANG_INDENT_REGULAR ? "regular" :
                 "none");
    } else if (strcmp(key, "extensions") == 0) {
        join_words(&lang->extensions, text, sizeof text);
    } else if (strcmp(key, "template-keys") == 0) {
        join_words(&lang->template_keys, text, sizeof text);
    } else if (strcmp(key, "electric") == 0) {
        join_words(&lang->electric, text, sizeof text);
    } else if (strcmp(key, "comment") == 0) {
        join_words(&lang->line_comments, text, sizeof text);
    } else if (strcmp(key, "classes") == 0) {
        /* The classes whose color a person may choose (item C174). */
        const unsigned set = lang_classes(lang);
        size_t i;

        text[0] = '\0';
        for (i = 0; i < LANG_CLASS_COUNT; i++) {
            if ((set & (1u << i)) != 0) {
                size_t used = strlen(text);

                snprintf(text + used, sizeof text - used, "%s%s",
                         used > 0 ? " " : "", lang_class_names[i]);
            }
        }
    } else if (strncmp(key, "sample-", 7) == 0) {
        /* The line of the example whose number follows (from one), or an
         * empty text after the last line (item C179). */
        unsigned long number = strtoul(key + 7, NULL, 10);

        if (number >= 1 && number <= lang->sample_count) {
            snprintf(text, sizeof text, "%s", lang->sample[number - 1]);
        }
    } else if (strcmp(key, "block-comments") == 0) {
        /* Each pair of marks is a line of "open close". */
        size_t i;

        for (i = 0; i < lang->block_comment_count; i++) {
            size_t used = strlen(text);

            snprintf(text + used, sizeof text - used, "%s%s %s",
                     used > 0 ? "\n" : "", lang->block_comments[i].open,
                     lang->block_comments[i].close);
        }
    } else if (strcmp(key, "comment-block") == 0) {
        snprintf(text, sizeof text, "%s",
                 lang->comment_block != 0 ? "true" : "false");
    } else if (strcmp(key, "sequence-end") == 0) {
        snprintf(text, sizeof text, "%lu", lang->sequence_end);
    } else if (strcmp(key, "code-column") == 0) {
        snprintf(text, sizeof text, "%lu", lang->code_column);
    } else if (strcmp(key, "case-sensitive") == 0) {
        snprintf(text, sizeof text, "%s",
                 lang->case_sensitive != 0 ? "true" : "false");
    }

    return macro_return_string(call, text);
}


/*
 * line_facts (line, indent, first, code): what the rules of a language need
 * to know of a line.  The result is 1 for a blank line, 2 for a comment line
 * of the fixed form (a mark in the comment column) and 0 for other lines.
 * indent is the column of the first byte which is not blank in the code area
 * (counted from zero), first its byte position from one (the length of the
 * line plus one for a blank line), and code the byte position from one where
 * the code area starts (1 for a language with no number area).
 */
static int
prim_line_facts(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    struct buffer *buffer = editor->view->buffer;
    size_t line = from_one(macro_arg_int(call, 0));
    size_t length = 0;
    const char *text;
    size_t i;
    size_t code;
    int result;

    if (lang == NULL || line >= buffer_line_count(buffer)) {
        return macro_return_int(call, 1);
    }
    text = buffer_line_text(buffer, line, &length);
    if (text == NULL) {
        return macro_return_int(call, 1);
    }
    code = lang_code_offset(lang, text, length);
    i = code;
    while (i < length && (text[i] == ' ' || text[i] == '\t')) {
        i++;
    }
    result = i == length ? 1 : 0;
    if (lang_column_comment(lang, text, length) != 0) {
        result = 2;
    }
    if (macro_out_int(call, 1, to_int(buffer_column_of_offset(buffer, line,
                                                              i))) != 0 ||
        macro_out_int(call, 2, to_one(i)) != 0 ||
        macro_out_int(call, 3, to_one(code)) != 0) {
        return 1;
    }

    return macro_return_int(call, result);
}


/* indent_text (width): the white space which makes a line start at the
 * column width, with tabs when the language uses them. */
static int
prim_indent_text(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    int64_t width = macro_arg_int(call, 0);
    size_t size;
    char *room;
    size_t used;
    int rc;

    if (lang == NULL || width < 0 || width > 4096) {
        return macro_return_string(call, "");
    }
    size = conv_size(width) + 16;
    room = malloc(size + 1);
    if (room == NULL) {
        return macro_fail(call, "out of memory");
    }
    used = lang_indent_text(lang, editor->view->buffer, conv_size(width),
                            room, size);
    room[used] = '\0';
    rc = macro_return_string(call, room);
    free(room);

    return rc;
}


/* indent_step (width, steps): the column of the indent level which is the
 * given number of steps deeper than the column width. */
static int
prim_indent_step(struct macro_call *call)
{
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    int64_t width = macro_arg_int(call, 0);
    int64_t steps = macro_arg_int(call, 1);
    size_t column;

    if (lang == NULL || width < 0 || steps < 0 || steps > 64 ||
        width > 4096) {
        return macro_return_int(call, width);
    }
    column = conv_size(width);
    while (steps > 0) {
        column = lang_step_up(lang, column);
        steps--;
    }

    return macro_return_int(call, to_int(column));
}


static int
prim_line_indent(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    size_t line = from_one(macro_arg_int(call, 0));

    if (line >= buffer_line_count(editor->view->buffer)) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, to_int(current_indent(editor->view->buffer,
                                                        line)));
}


static int
prim_set_indent(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = from_one(macro_arg_int(call, 0));
    int64_t width = macro_arg_int(call, 1);

    if (lang == NULL || width < 0 ||
        line >= buffer_line_count(editor->view->buffer)) {
        return macro_return_bool(call, false);
    }
    if (indent_line_to(editor, lang, line, conv_size(width)) != 0) {
        return macro_fail(call, "set_indent failed (memory)");
    }

    return macro_return_bool(call, true);
}


static int
prim_calc_indent(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = from_one(macro_arg_int(call, 0));

    if (lang == NULL) {
        return macro_return_int(call, 0);
    }
    if (line > buffer_line_count(editor->view->buffer)) {
        line = buffer_line_count(editor->view->buffer);
    }

    return macro_return_int(call, to_int(lang_calc_indent(&state->an, line)));
}


/* Whether the line holds only blanks and tabs (or nothing). */
static int
line_is_blank(const struct buffer *buffer, size_t line)
{
    size_t length;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t i;

    for (i = 0; i < length; i++) {
        if (text[i] != ' ' && text[i] != '\t') {
            return 0;
        }
    }

    return 1;
}


static int
prim_indent_line(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = from_one(macro_arg_int(call, 0));
    size_t width;

    if (lang == NULL || line >= buffer_line_count(editor->view->buffer)) {
        return macro_return_int(call, 0);
    }
    width = line_is_blank(editor->view->buffer, line) != 0 ? 0 :
        lang_calc_indent(&state->an, line);
    if (indent_line_to(editor, lang, line, width) != 0) {
        return macro_fail(call, "indent_line failed (memory)");
    }

    return macro_return_int(call, to_int(width));
}


/* The Enter key: re-indent a line which starts with a closing word, break
 * the line, and indent the new one by the rules of the language. */
static int
prim_lang_enter(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct view *view = editor->view;
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line;
    size_t length = 0;
    const char *text;
    size_t i;
    size_t width;

    /* In overwrite mode only a smart indenting language opens a line; in
     * any other text Enter just goes to the start of the next one. */
    if (editor->overwrite != 0 &&
        (lang == NULL || lang->indent_mode != LANG_INDENT_SMART)) {
        view_goto(view, view->line + 1, 0);

        return macro_return_int(call, 1);
    }
    if (lang == NULL || lang->indent_mode == LANG_INDENT_NONE) {
        if (view_enter(view) != 0) {
            return macro_fail(call, "Enter failed (memory)");
        }

        return macro_return_int(call, 1);
    }
    /* In overwrite mode, as with the indenting of the original, a new line is
     * opened after the end of this one: no line is split. */
    if (editor->overwrite != 0) {
        view_goto(view, view->line,
                  buffer_end_column(view->buffer, view->line));
    }
    line = view->line;
    if (lang->indent_mode == LANG_INDENT_SMART &&
        lang_line_electric(&state->an, line) != 0 &&
        indent_line_to(editor, lang, line,
                       lang_calc_indent(&state->an, line)) != 0) {
        return macro_fail(call, "Enter failed (memory)");
    }
    if (view_enter(view) != 0) {
        return macro_fail(call, "Enter failed (memory)");
    }
    text = buffer_line_text(view->buffer, line, &length);
    for (i = 0; text != NULL && i < length &&
             (text[i] == ' ' || text[i] == '\t'); i++) {
    }
    if (text != NULL && i == length && length > 0 &&
        buffer_replace_line(view->buffer, line, "", 0) != 0) {
        return macro_fail(call, "Enter failed (memory)");
    }
    lang_an_bind(&state->an, lang, view->buffer);
    width = lang_calc_indent(&state->an, line + 1);
    if (lang_set_line_indent(view->buffer, lang, line + 1, width) != 0) {
        return macro_fail(call, "Enter failed (memory)");
    }
    view_goto(view, line + 1, width);

    return macro_return_int(call, 1);
}


/* After a character was typed: if it is one of the electric characters of
 * the language and the line is one whose indent depends on its text, give
 * the line its indent. */
static int
prim_lang_electric(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    const char *typed = macro_arg_string(call, 0);
    size_t line = editor->view->line;
    size_t width;

    if (lang == NULL || lang->indent_mode != LANG_INDENT_SMART ||
        lang_words_has(&lang->electric, typed, strlen(typed), 1) == 0 ||
        lang_line_electric(&state->an, line) == 0) {
        return macro_return_bool(call, false);
    }
    width = lang_calc_indent(&state->an, line);
    if (width == current_indent(editor->view->buffer, line)) {
        return macro_return_bool(call, false);
    }
    if (indent_line_to(editor, lang, line, width) != 0) {
        return macro_fail(call, "lang_electric failed (memory)");
    }

    return macro_return_bool(call, true);
}


/* The lines "first" and "last" of a block operation, as zero based. */
static int
block_lines(struct macro_call *call, size_t *first, size_t *last)
{
    struct macro_editor *editor = editor_of(call);
    size_t lines = buffer_line_count(editor->view->buffer);

    *first = from_one(macro_arg_int(call, 0));
    *last = from_one(macro_arg_int(call, 1));
    if (*last < *first) {
        size_t swap = *first;

        *first = *last;
        *last = swap;
    }

    return lines == 0 || *first >= lines;
}


static int
prim_slide(struct macro_call *call, int out)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t first;
    size_t last;
    size_t changed;

    if (lang == NULL || block_lines(call, &first, &last) != 0) {
        return macro_return_int(call, 0);
    }
    changed = lang_slide(&state->an, editor->view->buffer, first, last, out);
    view_validate(editor->view);

    return macro_return_int(call, to_int(changed));
}


static int
prim_slide_in(struct macro_call *call)
{
    return prim_slide(call, 0);
}


static int
prim_slide_out(struct macro_call *call)
{
    return prim_slide(call, 1);
}


/* match_bracket (line, column, match_line, match_column): 1 and the place of
 * the partner, 0 if there is no bracket at the place, -1 if it has no
 * partner. */
static int
prim_match_bracket(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = from_one(macro_arg_int(call, 0));
    size_t column = from_one(macro_arg_int(call, 1));
    struct column_info info;
    size_t ml = 0;
    size_t mo = 0;
    enum lang_match result;

    if (lang == NULL || line >= buffer_line_count(editor->view->buffer)) {
        return macro_return_int(call, 0);
    }
    buffer_find_column(editor->view->buffer, line, column, &info);
    if (info.beyond != 0) {
        return macro_return_int(call, 0);
    }
    result = lang_match_bracket(&state->an, line, info.offset, 0, &ml, &mo);
    if (result == LANG_MATCH_NOT_BRACKET) {
        return macro_return_int(call, 0);
    }
    if (result == LANG_MATCH_NONE) {
        return macro_return_int(call, -1);
    }
    if (macro_out_int(call, 2, to_one(ml)) != 0 ||
        macro_out_int(call, 3, to_one(buffer_column_of_offset(
                                          editor->view->buffer, ml, mo))) !=
        0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/*
 * check_brackets (angles, line, column, text): 0 if every bracket of the
 * buffer has its partner.  Otherwise the first wrong one is given (line and
 * column from one, and the bracket as a string), and the result says what is
 * wrong: 1 an opening bracket which is never closed (the innermost), 2 a
 * closing bracket with nothing open, 3 a closing bracket which does not
 * belong to the opening one.
 */
static int
prim_check_brackets(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = 0;
    size_t offset = 0;
    int bracket = 0;
    char text[2];
    enum lang_problem problem;

    if (lang == NULL) {
        return macro_return_int(call, 0);
    }
    problem = lang_check_brackets(&state->an, macro_arg_int(call, 0) != 0,
                                  &line, &offset, &bracket);
    if (problem == LANG_PROBLEM_NONE) {
        return macro_return_int(call, 0);
    }
    text[0] = conv_char(bracket);
    text[1] = '\0';
    if (macro_out_int(call, 1, to_one(line)) != 0 ||
        macro_out_int(call, 2, to_one(buffer_column_of_offset(
                                          editor->view->buffer, line,
                                          offset))) != 0 ||
        macro_out_string(call, 3, text) != 0) {
        return 1;
    }

    return macro_return_int(call, problem == LANG_PROBLEM_UNMATCHED_OPEN ? 1 :
                            problem == LANG_PROBLEM_UNMATCHED_CLOSE ? 2 : 3);
}


/* line_roles (line, roles): one letter for each byte of the line: "." plain,
 * "c" comment, "s" string, "h" character, "k" keyword, "n" number, "p"
 * directive.  The result is the length of the line. */
static int
prim_line_roles(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    size_t line = from_one(macro_arg_int(call, 0));
    const unsigned char *roles;
    size_t length;
    char *letters;
    size_t i;
    int rc;

    if (lang == NULL || line >= buffer_line_count(editor->view->buffer)) {
        return macro_return_int(call, 0);
    }
    length = lang_an_roles(&state->an, line, &roles);
    letters = malloc(length + 1);
    if (letters == NULL) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < length; i++) {
        letters[i] = LANG_ROLE_LETTERS[roles[i]];
    }
    letters[length] = '\0';
    rc = macro_out_string(call, 1, letters);
    free(letters);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, to_int(length));
}


/* routine_list (list): the routines of the buffer as the list name, line, name,
 * line and so on (lines from one).  The result is the number of routines. */
static int
prim_routines(struct macro_call *call)
{
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);
    struct lang_routine *routines = NULL;
    size_t count = 0;
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (lang != NULL && lang_routines(&state->an, &routines, &count) != 0) {
        macro_value_clear(&list);

        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        rc = macro_value_set_string(&item, routines[i].name);
        if (rc == 0) {
            rc = macro_list_append(list.list, &item);
        }
        macro_value_clear(&item);
        if (rc == 0) {
            macro_value_set_int(&item, to_one(routines[i].line));
            rc = macro_list_append(list.list, &item);
        }
        if (rc != 0) {
            free(routines);
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
    }
    free(routines);
    rc = macro_out_value(call, 0, &list);
    macro_value_clear(&list);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, to_int(count));
}


/* detect_language (source): the language which the registry finds for the
 * buffer now (without changing anything), and the rule which decided. */
static int
prim_detect_language(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state = state_of(editor);
    const struct language *lang;
    enum lang_source source = LANG_SOURCE_NONE;
    const char *path = editor->file != NULL && editor->file->path != NULL ?
        editor->file->path : "";

    if (state == NULL) {
        return macro_return_string(call, "");
    }
    scan_dirs(state);
    lang = lang_registry_detect(&state->set, path, editor->view->buffer,
                                config_lookup, NULL, &source);
    if (macro_out_string(call, 0, lang_source_name(source)) != 0) {
        return 1;
    }

    return macro_return_string(call, lang != NULL ? lang->name : "");
}


/* language_param (name, key, value): change a parameter of the language
 * (the one of the buffer for an empty name).  Returns 1, or 0 with a
 * message when the key or the value is wrong. */
static int
prim_language_param(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *current = bind(call, &state);
    const char *name = macro_arg_string(call, 0);
    const char *key = macro_arg_string(call, 1);
    const char *value = macro_arg_string(call, 2);
    struct language *target = NULL;
    char error[160];
    char text[256];
    size_t i;

    if (state == NULL) {
        return macro_return_bool(call, false);
    }
    for (i = 0; i < state->set.count; i++) {
        struct language *item = state->set.items[i];

        if (name[0] == '\0' ? item == current : strcmp(item->name, name) == 0) {
            target = item;
        }
    }
    if (target == NULL) {
        macro_call_message(call, 1, "There is no such language.");

        return macro_return_bool(call, false);
    }
    if (lang_param_set(target, key, value, error, sizeof error) != 0) {
        snprintf(text, sizeof text, "%s.", error);
        macro_call_message(call, 1, text);

        return macro_return_bool(call, false);
    }
    if (target == current) {
        lang_apply_tabs(target, editor->view->buffer);
    }

    return macro_return_bool(call, true);
}


/* reapply_language (): give the buffer the tab stops of its language again
 * and run the hook of the language.  Returns true if the buffer has a
 * language. */
static int
prim_reapply_language(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_lang *state;
    const struct language *lang = bind(call, &state);

    if (lang == NULL) {
        return macro_return_bool(call, false);
    }
    lang_apply_tabs(lang, editor->view->buffer);
    run_hook(state, lang, "reapply");

    return macro_return_bool(call, true);
}


/* language_notes (text): what is wrong in the configuration of the
 * languages or in a hook, one sentence for each line.  Returns 1 if there
 * is something. */
static int
prim_language_notes(struct macro_call *call)
{
    struct macro_lang *state = state_of(editor_of(call));

    if (state != NULL) {
        scan_dirs(state);
    }
    if (state == NULL || state->notes[0] == '\0') {
        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 0, state->notes) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


void
macro_lang_add_note(struct macro_editor *editor, const char *text)
{
    struct macro_lang *state = state_of(editor);
    size_t used;

    if (state == NULL) {
        return;
    }
    scan_dirs(state);
    if (strstr(state->notes, text) != NULL) {
        return;
    }
    used = strlen(state->notes);
    if (used < sizeof state->notes) {
        snprintf(state->notes + used, sizeof state->notes - used, "%s\n",
                 text);
    }
}


/* language_note_add (text): add a sentence to the notes which language_notes
 * tells (a sentence is added once).  Returns 1. */
static int
prim_language_note_add(struct macro_call *call)
{
    macro_lang_add_note(editor_of(call), macro_arg_string(call, 0));

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "language_for_extension", "s", prim_language_for_extension },
    { "set_language", "s", prim_set_language },
    { "inq_language", "", prim_inq_language },
    { "language_names", "L", prim_language_names },
    { "inq_macro_dirs", "L", prim_inq_macro_dirs },
    { "language_setting", "ss", prim_language_setting },
    { "detect_language", "S", prim_detect_language },
    { "language_param", "sss", prim_language_param },
    { "reapply_language", "", prim_reapply_language },
    { "language_notes", "S", prim_language_notes },
    { "language_note_add", "s", prim_language_note_add },
    { "line_facts", "iIII", prim_line_facts },
    { "indent_text", "i", prim_indent_text },
    { "indent_step", "ii", prim_indent_step },
    { "line_indent", "i", prim_line_indent },
    { "set_indent", "ii", prim_set_indent },
    { "calc_indent", "i", prim_calc_indent },
    { "indent_line", "i", prim_indent_line },
    { "lang_enter", "", prim_lang_enter },
    { "lang_electric", "s", prim_lang_electric },
    { "slide_in", "ii", prim_slide_in },
    { "slide_out", "ii", prim_slide_out },
    { "match_bracket", "iiII", prim_match_bracket },
    { "check_brackets", "iIIS", prim_check_brackets },
    { "line_roles", "iS", prim_line_roles },
    { "routine_list", "L", prim_routines }
};


int
macro_lang_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
