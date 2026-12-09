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
 * The build: commands, the job and the error list.  See build.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "build.h"
#include "conv.h"
#include "unused.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_DATA_FILE 262144
#define MAX_FORMATS 32
#define FORMAT_NAME 64
#define POLL_MS 50
#define RUN_LIMIT 4194304
#define SEARCH_LEVELS 64

#define TABLE_FILE "tools/compile.txt"


void
build_init(struct build *build, build_notify_fn notify, void *context)
{
    memset(build, 0, sizeof *build);
    jobs_init(&build->jobs);
    lines_init(&build->output);
    error_list_init(&build->errors);
    error_parser_init(&build->parser);
    build->notify = notify;
    build->context = context;
}


void
build_free(struct build *build)
{
    jobs_free(&build->jobs);
    lines_free(&build->output);
    error_list_free(&build->errors);
    error_parser_free(&build->parser);
    build->job = 0;
}


void
build_set_dirs(struct build *build, char dirs[][PATH_MAX], size_t count)
{
    size_t i;

    build->dir_count = count < BUILD_DIRS ? count : BUILD_DIRS;
    for (i = 0; i < build->dir_count; i++) {
        snprintf(build->dirs[i], PATH_MAX, "%s", dirs[i]);
    }
}


static void
tell(struct build *build, int is_error, const char *text)
{
    if (build->notify != NULL) {
        build->notify(build->context, is_error, text);
    }
}


/* The data files. */

/* Read a whole file; a block from malloc, or NULL. */
static char *
read_file(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *text;

    if (stream == NULL) {
        return NULL;
    }
    text = malloc(MAX_DATA_FILE + 1);
    if (text == NULL) {
        fclose(stream);

        return NULL;
    }
    *length = fread(text, 1, MAX_DATA_FILE, stream);
    fclose(stream);
    text[*length] = '\0';

    return text;
}


/* The next word of a line: it ends with a NUL and "rest" is the text after
 * it, without the blanks in front.  Returns NULL if there is no word. */
static char *
next_word(char **rest)
{
    char *word = *rest;
    size_t length;

    while (*word == ' ' || *word == '\t') {
        word++;
    }
    if (*word == '\0') {
        *rest = word;

        return NULL;
    }
    length = strcspn(word, " \t");
    if (word[length] != '\0') {
        word[length] = '\0';
        length++;
    }
    *rest = word + length;
    while (**rest == ' ' || **rest == '\t') {
        (*rest)++;
    }

    return word;
}


/* Read one line of the table of commands into a rule. */
static int
parse_rule(struct build_rule *rule, char *line, const char **what)
{
    char *rest = line;
    char *extension = next_word(&rest);
    char *condition = next_word(&rest);

    memset(rule, 0, sizeof *rule);
    if (extension == NULL || condition == NULL) {
        *what = "a line has an extension, a condition and a command.";

        return 1;
    }
    if (strlen(extension) >= sizeof rule->extension) {
        *what = "the extension is too long.";

        return 1;
    }
    strcpy(rule->extension, extension);
    if (strcmp(condition, "always") == 0) {
        rule->condition = BUILD_ALWAYS;
    } else if (strcmp(condition, "file") == 0 ||
               strcmp(condition, "program") == 0) {
        char *argument = next_word(&rest);

        rule->condition = condition[0] == 'f' ? BUILD_FILE : BUILD_PROGRAM;
        if (argument == NULL || strlen(argument) >= sizeof rule->argument) {
            *what = "the condition needs a name (at most 127 bytes).";

            return 1;
        }
        strcpy(rule->argument, argument);
    } else {
        *what = "the condition is always, file NAME or program NAME.";

        return 1;
    }
    if (rest[0] == '\0' || strlen(rest) >= sizeof rule->command) {
        *what = "the command is missing or too long.";

        return 1;
    }
    strcpy(rule->command, rest);

    return 0;
}


/* Read the table of commands.  Returns nonzero on a mistake in a line. */
static int
parse_table(struct build *build, const char *name, const char *text,
            size_t length, char *message, size_t size)
{
    char line[BUILD_COMMAND + 2 * BUILD_ARGUMENT];
    size_t at = 0;
    size_t number = 0;

    while (at < length) {
        size_t end = at;
        size_t used;
        const char *what = NULL;
        char *first;

        while (end < length && text[end] != '\n') {
            end++;
        }
        number++;
        if (end - at >= sizeof line) {
            snprintf(message, size, "%s:%zu: the line is too long.", name,
                     number);

            return 1;
        }
        memcpy(line, text + at, end - at);
        line[end - at] = '\0';
        at = end < length ? end + 1 : end;
        used = strlen(line);
        while (used > 0 && (line[used - 1] == '\r' || line[used - 1] == ' ' ||
                            line[used - 1] == '\t')) {
            used--;
            line[used] = '\0';
        }
        first = line;
        while (*first == ' ' || *first == '\t') {
            first++;
        }
        if (*first == '\0' || *first == '#') {
            continue;
        }
        if (build->rule_count >= BUILD_RULES) {
            snprintf(message, size, "%s:%zu: there are too many lines.", name,
                     number);

            return 1;
        }
        if (parse_rule(&build->rule[build->rule_count], first, &what) != 0) {
            snprintf(message, size, "%s:%zu: %s", name, number, what);

            return 1;
        }
        build->rule_count++;
    }

    return 0;
}


/* The first directory of the macro path which has the file.  Returns 1 and
 * its index, or 0. */
static int
find_in_dirs(const struct build *build, const char *relative, size_t *index)
{
    char path[PATH_MAX * 2];
    size_t i;

    for (i = 0; i < build->dir_count; i++) {
        snprintf(path, sizeof path, "%s/%s", build->dirs[i], relative);
        if (access(path, R_OK) == 0) {
            *index = i;

            return 1;
        }
    }

    return 0;
}


struct format_entry {
    char name[FORMAT_NAME];
    size_t dir;
};


/* The format files of one directory, added to the list (a name already in
 * the list is not added: the directory before has it). */
static void
collect_formats(const struct build *build, size_t dir,
                struct format_entry *list, size_t *count)
{
    char path[PATH_MAX * 2];
    DIR *stream;
    struct dirent *entry;

    snprintf(path, sizeof path, "%s/tools", build->dirs[dir]);
    stream = opendir(path);
    if (stream == NULL) {
        return;
    }
    while ((entry = readdir(stream)) != NULL) {
        size_t length = strlen(entry->d_name);
        size_t i;
        int known = 0;

        if (length <= 4 || length >= FORMAT_NAME ||
            strcmp(entry->d_name + length - 4, ".fmt") != 0) {
            continue;
        }
        for (i = 0; i < *count; i++) {
            if (strcmp(list[i].name, entry->d_name) == 0) {
                known = 1;
            }
        }
        if (known == 0 && *count < MAX_FORMATS) {
            strcpy(list[*count].name, entry->d_name);
            list[*count].dir = dir;
            (*count)++;
        }
    }
    closedir(stream);
}


int
build_load(struct build *build, char *message, size_t size)
{
    struct format_entry formats[MAX_FORMATS];
    size_t count = 0;
    size_t i;
    size_t j;
    size_t found = 0;
    int failed = 0;

    message[0] = '\0';
    if (build->state == BUILD_RUNNING) {
        return 0;
    }
    build->rule_count = 0;
    error_parser_clear_rules(&build->parser);
    if (find_in_dirs(build, TABLE_FILE, &found) == 0) {
        snprintf(message, size, "The table of build commands (%s) was not "
                 "found in the macro directories.", TABLE_FILE);
        failed = 1;
    } else {
        char path[PATH_MAX * 2];
        size_t length = 0;
        char *text;

        snprintf(path, sizeof path, "%s/%s", build->dirs[found], TABLE_FILE);
        text = read_file(path, &length);
        if (text == NULL) {
            snprintf(message, size, "Cannot read %s.", path);
            failed = 1;
        } else if (parse_table(build, path, text, length, message, size) !=
                   0) {
            failed = 1;
        }
        free(text);
    }
    for (i = 0; i < build->dir_count; i++) {
        collect_formats(build, i, formats, &count);
    }
    for (i = 1; i < count; i++) {
        struct format_entry moving = formats[i];

        for (j = i; j > 0 && strcmp(formats[j - 1].name, moving.name) > 0;
             j--) {
            formats[j] = formats[j - 1];
        }
        formats[j] = moving;
    }
    for (i = 0; i < count; i++) {
        char path[PATH_MAX * 2];
        char detail[BUILD_MESSAGE];
        size_t length = 0;
        char *text;

        snprintf(path, sizeof path, "%s/tools/%s", build->dirs[formats[i].dir],
                 formats[i].name);
        text = read_file(path, &length);
        if (text == NULL) {
            continue;
        }
        if (error_parser_load(&build->parser, path, text, length, detail,
                              sizeof detail) != 0 && failed == 0) {
            snprintf(message, size, "%s", detail);
            failed = 1;
        }
        free(text);
    }

    return failed;
}


int
build_set_command(struct build *build, const char *extension,
                  const char *command)
{
    size_t i;

    if (strlen(extension) >= BUILD_EXTENSION || strlen(command) >=
        BUILD_COMMAND) {
        return 1;
    }
    for (i = 0; i < build->override_count; i++) {
        if (strcmp(build->override[i].extension, extension) == 0) {
            break;
        }
    }
    if (command[0] == '\0') {
        if (i < build->override_count) {
            build->override_count--;
            build->override[i] = build->override[build->override_count];
        }

        return 0;
    }
    if (i == build->override_count) {
        if (build->override_count >= BUILD_OVERRIDES) {
            return 1;
        }
        build->override_count++;
    }
    memset(&build->override[i], 0, sizeof build->override[i]);
    strcpy(build->override[i].extension, extension);
    build->override[i].condition = BUILD_ALWAYS;
    strcpy(build->override[i].command, command);

    return 0;
}


/* The plan. */

/* Copy "length" bytes of text into a buffer, cut if it is too small. */
static void
copy_part(char *to, size_t size, const char *from, size_t length)
{
    if (length >= size) {
        length = size - 1;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


/* The directory part of a path: "/a/b" gives "/a", "/a" gives "/". */
static void
directory_of(const char *path, char *directory, size_t size)
{
    const char *slash = strrchr(path, '/');

    if (slash == NULL) {
        snprintf(directory, size, ".");
    } else if (slash == path) {
        snprintf(directory, size, "/");
    } else {
        copy_part(directory, size, path, conv_size(slash - path));
    }
}


/* Look for a file in a directory and in the directories above it.  Returns 1
 * and the directory where it was found, or 0. */
static int
search_upwards(const char *start, const char *name, char *found, size_t size)
{
    char directory[PATH_MAX];
    char path[PATH_MAX * 2];
    size_t level;

    snprintf(directory, sizeof directory, "%s", start);
    for (level = 0; level < SEARCH_LEVELS; level++) {
        char parent[PATH_MAX];

        snprintf(path, sizeof path, "%s/%s", directory, name);
        if (access(path, F_OK) == 0) {
            snprintf(found, size, "%s", directory);

            return 1;
        }
        if (strcmp(directory, "/") == 0 || strcmp(directory, ".") == 0) {
            break;
        }
        directory_of(directory, parent, sizeof parent);
        snprintf(directory, sizeof directory, "%s", parent);
    }

    return 0;
}


/* Whether a program is found: by its path if the name has a slash, and in
 * the directories of PATH if not. */
static int
program_exists(const char *name)
{
    const char *path = getenv("PATH");
    char candidate[PATH_MAX * 2];
    struct stat info;

    if (strchr(name, '/') != NULL) {
        return stat(name, &info) == 0 && S_ISREG(info.st_mode) &&
            access(name, X_OK) == 0;
    }
    while (path != NULL && *path != '\0') {
        size_t length = strcspn(path, ":");
        char part[PATH_MAX];

        copy_part(part, sizeof part, path, length);
        snprintf(candidate, sizeof candidate, "%s/%s",
                 length != 0 ? part : ".", name);
        if (stat(candidate, &info) == 0 && S_ISREG(info.st_mode) &&
            access(candidate, X_OK) == 0) {
            return 1;
        }
        path += length;
        if (*path == ':') {
            path++;
        }
    }

    return 0;
}


/* Append text to a buffer; returns nonzero if it does not fit. */
static int
put(char *out, size_t size, size_t *used, const char *text, size_t length)
{
    if (*used + length >= size) {
        return 1;
    }
    memcpy(out + *used, text, length);
    *used += length;
    out[*used] = '\0';

    return 0;
}


/* Append text quoted for the shell: in single quotes, a quote as '\''. */
static int
put_quoted(char *out, size_t size, size_t *used, const char *text)
{
    size_t at = 0;

    if (put(out, size, used, "'", 1) != 0) {
        return 1;
    }
    while (text[at] != '\0') {
        size_t length = strcspn(text + at, "'");

        if (put(out, size, used, text + at, length) != 0) {
            return 1;
        }
        at += length;
        if (text[at] == '\'') {
            if (put(out, size, used, "'\\''", 4) != 0) {
                return 1;
            }
            at++;
        }
    }

    return put(out, size, used, "'", 1);
}


/* What the % words of a command stand for. */
struct words {
    const char *relative;       /* The word %f. */
    const char *full;           /* The word %F. */
    const char *stem;           /* The word %b. */
    const char *directory;      /* The word %d. */
    const char *program;        /* The word %p. */
};


/* Make the command from a template: %f the name of the file (relative to
 * the directory of the command, or whole), %F the whole name, %b the name
 * without directory and extension, %d the directory of the command, %p the
 * directory of the program, %% a percent sign.  Each is quoted for the
 * shell. */
static int
expand(const char *template, const struct words *words, char *out,
       size_t size, char *message, size_t message_size)
{
    size_t used = 0;
    size_t at;

    out[0] = '\0';
    for (at = 0; template[at] != '\0'; at++) {
        const char *value = NULL;

        if (template[at] != '%') {
            if (put(out, size, &used, template + at, 1) != 0) {
                snprintf(message, message_size, "The command is too long.");

                return 1;
            }
            continue;
        }
        at++;
        switch (template[at]) {
        case 'f':
            value = words->relative;
            break;
        case 'F':
            value = words->full;
            break;
        case 'b':
            value = words->stem;
            break;
        case 'd':
            value = words->directory;
            break;
        case 'p':
            value = words->program;
            break;
        case '%':
            if (put(out, size, &used, "%", 1) != 0) {
                snprintf(message, message_size, "The command is too long.");

                return 1;
            }
            continue;
        default:
            snprintf(message, message_size,
                     "The command has an unknown word %%%c.",
                     template[at] != '\0' ? template[at] : ' ');

            return 1;
        }
        if (value == NULL) {
            snprintf(message, message_size,
                     "The command needs a file name, and there is none.");

            return 1;
        }
        if (put_quoted(out, size, &used, value) != 0) {
            snprintf(message, message_size, "The command is too long.");

            return 1;
        }
    }

    return 0;
}


/* Work out the words for a file: its name relative to the directory the
 * command runs in (when it is inside it), the whole name, and the name
 * without directory and extension.  An empty "full" gives NULL for all. */
static void
make_words(struct words *words, const char *full, const char *run,
           char *relative, size_t relative_size, char *stem, size_t stem_size)
{
    size_t run_length = strlen(run);
    size_t stem_length;
    const char *slash;
    const char *name;
    const char *dot;

    memset(words, 0, sizeof *words);
    if (full[0] == '\0') {
        return;
    }
    snprintf(relative, relative_size, "%s", full);
    if (strncmp(full, run, run_length) == 0 && full[run_length] == '/' &&
        strcmp(run, "/") != 0) {
        snprintf(relative, relative_size, "%s", full + run_length + 1);
    }
    slash = strrchr(full, '/');
    name = slash != NULL ? slash + 1 : full;
    dot = strrchr(name, '.');
    stem_length = strlen(name);
    if (dot != NULL) {
        stem_length = conv_size(dot - name);
    }
    copy_part(stem, stem_size, name, stem_length);
    words->full = full;
    words->relative = relative;
    words->stem = stem;
}


/* The extension (the text after the last dot of the last name, or "") of a
 * path. */
static const char *
extension_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *name = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(name, '.');

    return dot != NULL ? dot + 1 : "";
}


/* The name of a path made whole and plain. */
static int
whole_path(const char *path, char *result, size_t size)
{
    char joined[PATH_MAX * 2];
    char directory[PATH_MAX];

    if (path[0] != '/') {
        if (getcwd(directory, sizeof directory) == NULL) {
            return 1;
        }
        snprintf(joined, sizeof joined, "%s/%s", directory, path);
    } else {
        snprintf(joined, sizeof joined, "%s", path);
    }

    return error_normalize_path(joined, result, size);
}


/* Find the directory a rule runs in, or return 0 if its condition does not
 * hold. */
static int
condition_holds(const struct build_rule *rule, const char *directory,
                char *run_directory, size_t size)
{
    snprintf(run_directory, size, "%s", directory);
    switch (rule->condition) {
    case BUILD_ALWAYS:
        return 1;
    case BUILD_FILE:
        return search_upwards(directory, rule->argument, run_directory, size);
    case BUILD_PROGRAM:
        return program_exists(rule->argument);
    default:
        break;
    }

    return 0;
}


int
build_file_directory(const char *path, char *directory, size_t size)
{
    char full[PATH_MAX * 2];

    if (path == NULL || path[0] == '\0') {
        return getcwd(directory, size) == NULL;
    }
    if (whole_path(path, full, sizeof full) != 0) {
        return 1;
    }
    directory_of(full, directory, size);

    return 0;
}


/* The directory of the program: the list of directories ends with the two
 * defaults of macro_dirs, and the first of them is the directory macros in
 * the directory of the program. */
static void
program_directory(const struct build *build, char *program, size_t size)
{
    char *slash;

    if (build->dir_count < 2) {
        snprintf(program, size, ".");

        return;
    }
    snprintf(program, size, "%s", build->dirs[build->dir_count - 2]);
    slash = strrchr(program, '/');
    if (slash == program) {
        slash[1] = '\0';
    } else if (slash != NULL) {
        *slash = '\0';
    }
}


int
build_plan_for(struct build *build, const char *path, struct build_plan *plan,
               char *message, size_t size)
{
    char full[PATH_MAX * 2];
    char directory[PATH_MAX];
    char relative[PATH_MAX * 2];
    char stem[PATH_MAX];
    char run[PATH_MAX];
    char program[PATH_MAX];
    char host[HOST_MAX];
    char remote_path[PATH_MAX];
    const char *extension = "";
    struct words words;
    size_t i;
    size_t pass;
    int remote = path != NULL && remote_is_name(path) != 0;
    long number = 0;

    message[0] = '\0';
    full[0] = '\0';
    plan->host[0] = '\0';
    plan->prefix[0] = '\0';
    if (remote != 0) {
        if (remote_parse(path, host, sizeof host, remote_path,
                         sizeof remote_path, message, size) != 0) {
            return 1;
        }
        if (remote_path[0] != '/') {
            snprintf(message, size, "The remote file name is not whole.");

            return 1;
        }
        if (error_normalize_path(remote_path, full, sizeof full) != 0) {
            snprintf(message, size, "Cannot find the name of the file.");

            return 1;
        }
        directory_of(full, directory, sizeof directory);
        extension = extension_of(full);
        snprintf(plan->host, sizeof plan->host, "%s", host);
        snprintf(plan->prefix, sizeof plan->prefix, "/ssh:%s:", host);
        if (build->answer_valid == 0 || strcmp(build->answer_path, path) !=
            0) {
            snprintf(message, size, "The conditions of the build table have "
                     "not been tested on %s yet.", host);

            return 1;
        }
    } else if (path != NULL && path[0] != '\0') {
        if (whole_path(path, full, sizeof full) != 0) {
            snprintf(message, size, "Cannot find the name of the file.");

            return 1;
        }
        directory_of(full, directory, sizeof directory);
        extension = extension_of(full);
    } else if (getcwd(directory, sizeof directory) == NULL) {
        snprintf(message, size, "Cannot find the working directory.");

        return 1;
    }
    for (pass = 0; pass < 2; pass++) {
        size_t count = pass == 0 ? build->override_count : build->rule_count;

        for (i = 0; i < count; i++) {
            const struct build_rule *rule = pass == 0 ? &build->override[i] :
                &build->rule[i];

            if (strcmp(rule->extension, extension) != 0) {
                continue;
            }
            if (remote != 0) {
                int holds = build->answer_rule == number;

                number++;
                snprintf(run, sizeof run, "%s", build->answer_directory);
                if (holds == 0) {
                    continue;
                }
            } else if (condition_holds(rule, directory, run, sizeof run) ==
                       0) {
                continue;
            }
            make_words(&words, full, run, relative, sizeof relative, stem,
                       sizeof stem);
            words.directory = run;
            program_directory(build, program, sizeof program);
            words.program = program;
            if (expand(rule->command, &words, plan->command,
                       sizeof plan->command, message, size) != 0) {
                return 1;
            }
            snprintf(plan->directory, sizeof plan->directory, "%s", run);

            return 0;
        }
    }
    snprintf(message, size, "There is no build command for %s%s%s.",
             extension[0] != '\0' ? "the extension " : "files",
             extension[0] != '\0' ? extension : "",
             extension[0] != '\0' ? "" : " without one");

    return 1;
}


int
build_remote_rules(struct build *build, const char *path, char *text,
                   size_t size, char *message, size_t message_size)
{
    char host[HOST_MAX];
    char remote_path[PATH_MAX];
    char full[PATH_MAX * 2];
    char directory[PATH_MAX];
    const char *extension;
    size_t used;
    size_t pass;
    size_t i;
    long number = 0;
    int added;

    text[0] = '\0';
    if (path == NULL || remote_is_name(path) == 0) {
        snprintf(message, message_size, "That is not a remote file name.");

        return 1;
    }
    if (remote_parse(path, host, sizeof host, remote_path, sizeof remote_path,
                     message, message_size) != 0) {
        return 1;
    }
    if (remote_path[0] != '/' ||
        error_normalize_path(remote_path, full, sizeof full) != 0) {
        snprintf(message, message_size, "The remote file name is not whole.");

        return 1;
    }
    directory_of(full, directory, sizeof directory);
    extension = extension_of(full);
    added = snprintf(text, size, "%s\n", directory);
    if (added < 0 || conv_size(added) >= size) {
        snprintf(message, message_size, "The directory is too long.");

        return 1;
    }
    used = conv_size(added);
    for (pass = 0; pass < 2; pass++) {
        size_t count = pass == 0 ? build->override_count : build->rule_count;

        for (i = 0; i < count; i++) {
            const struct build_rule *rule = pass == 0 ? &build->override[i] :
                &build->rule[i];
            const char *kind = rule->condition == BUILD_FILE ? "file" :
                rule->condition == BUILD_PROGRAM ? "program" : "always";

            if (strcmp(rule->extension, extension) != 0) {
                continue;
            }
            added = snprintf(text + used, size - used, "%ld\t%s\t%s\n",
                             number, kind, rule->argument);
            if (added < 0 || conv_size(added) >= size - used) {
                snprintf(message, message_size, "Too many rules.");

                return 1;
            }
            used += conv_size(added);
            number++;
        }
    }

    return 0;
}


void
build_remote_answer(struct build *build, const char *path, long rule,
                    const char *directory)
{
    snprintf(build->answer_path, sizeof build->answer_path, "%s", path);
    snprintf(build->answer_directory, sizeof build->answer_directory, "%s",
             directory);
    build->answer_rule = rule;
    build->answer_valid = 1;
}


/* The job. */

static const char *
plural(size_t count)
{
    return count == 1 ? "" : "s";
}


/* Give the lines which the parser has not seen to the parser. */
static void
parse_new_lines(struct build *build)
{
    while (build->parsed < build->output.count) {
        error_parser_line(&build->parser, &build->errors,
                          build->output.line[build->parsed], build->parsed);
        build->parsed++;
    }
}


static void
on_output(void *context, int id, const char *data, size_t length)
{
    struct build *build = context;

    LMSB_UNUSED(id);
    lines_feed(&build->output, data, length);
    parse_new_lines(build);
}


static void
on_done(void *context, int id, const struct job_result *result)
{
    struct build *build = context;
    char text[BUILD_MESSAGE];
    size_t errors = build->errors.found[ERROR_KIND_ERROR];
    size_t warnings = build->errors.found[ERROR_KIND_WARNING];

    LMSB_UNUSED(id);
    lines_finish(&build->output);
    parse_new_lines(build);
    build->job = 0;
    build->truncated = result->truncated;
    build->exit_status = result->status;
    if (result->signaled != 0 && build->user_stopped != 0) {
        build->state = BUILD_STOPPED;
        snprintf(text, sizeof text, "Build stopped.");
    } else if (result->signaled != 0) {
        build->state = BUILD_STOPPED;
        snprintf(text, sizeof text, "Build stopped: signal %d, %zu error%s, "
                 "%zu warning%s.%s", result->status, errors, plural(errors),
                 warnings, plural(warnings),
                 result->truncated != 0 ? "  The output was cut." : "");
    } else {
        build->state = result->status == 0 ? BUILD_SUCCEEDED : BUILD_FAILED;
        snprintf(text, sizeof text, "Build ended: exit status %d, %zu error%s, "
                 "%zu warning%s.%s", result->status, errors, plural(errors),
                 warnings, plural(warnings),
                 result->truncated != 0 ? "  The output was cut." : "");
    }
    tell(build, build->state != BUILD_SUCCEEDED, text);
}


/* Start the job.  "shell" is the line which is run, in "run_in" (NULL: the
 * working directory); "command" and "directory" are what the person sees and
 * what the names of the errors are relative to, and "prefix" goes before the
 * whole names of the errors (the name of another computer, or ""). */
static int
start_job(struct build *build, const char *shell, const char *run_in,
          const char *command, const char *directory, const char *prefix,
          int modes, char *message, size_t size)
{
    static const char *const environment[] = {
        "LC_MESSAGES=C", "TERM=dumb", NULL
    };
    struct job_spec spec;
    int id;

    if (build->state == BUILD_RUNNING) {
        snprintf(message, size, "A build is running; stop it first.");

        return 1;
    }
    memset(&spec, 0, sizeof spec);
    spec.shell = shell;
    spec.directory = run_in;
    spec.env = environment;
    spec.limit = build->limit;
    spec.output = on_output;
    spec.done = on_done;
    spec.context = build;
    id = jobs_start(&build->jobs, &spec, message, size);
    if (id == 0) {
        return 1;
    }
    lines_clear(&build->output);
    error_list_clear(&build->errors);
    build->parsed = 0;
    if (error_parser_start(&build->parser, directory,
                           (modes & BUILD_WARNINGS_ONLY) != 0) != 0 ||
        error_parser_set_prefix(&build->parser, prefix) != 0) {
        jobs_stop(&build->jobs, id, 1);
    }
    build->job = id;
    build->state = BUILD_RUNNING;
    build->exit_status = 0;
    build->truncated = 0;
    build->user_stopped = 0;
    snprintf(build->command, sizeof build->command, "%s", command);
    snprintf(build->directory, sizeof build->directory, "%s", directory);

    return 0;
}


int
build_start(struct build *build, const char *command, const char *directory,
            int modes, char *message, size_t size)
{
    char here[PATH_MAX];

    if (directory == NULL || directory[0] == '\0') {
        if (getcwd(here, sizeof here) == NULL) {
            snprintf(message, size, "Cannot find the working directory.");

            return 1;
        }
        directory = here;
    }

    return start_job(build, command, directory, command, directory, "",
                     modes, message, size);
}


int
build_start_remote(struct build *build, const char *line, const char *command,
                   const char *directory, const char *prefix, int modes,
                   char *message, size_t size)
{
    return start_job(build, line, NULL, command, directory, prefix, modes,
                     message, size);
}


void
build_poll(struct build *build)
{
    jobs_poll(&build->jobs, 0);
}


int
build_wait_ms(const struct build *build)
{
    return jobs_active(&build->jobs) != 0 ? POLL_MS : -1;
}


void
build_set_idle(struct build *build, build_idle_fn idle, void *context)
{
    build->idle = idle;
    build->idle_context = context;
}


void
build_wait(struct build *build)
{
    size_t lines = 0;
    int shown = 0;
    int requests = 0;

    while (build->state == BUILD_RUNNING) {
        jobs_poll(&build->jobs, build->idle != NULL ? BUILD_IDLE_MS : -1);
        if (build->idle == NULL || build->state != BUILD_RUNNING) {
            continue;
        }
        if ((shown == 0 || build->output.count != lines) && requests == 0) {
            char text[BUILD_MESSAGE];

            shown = 1;
            lines = build->output.count;
            snprintf(text, sizeof text, "Building: %zu line%s of output; Esc "
                     "stops it.", lines, plural(lines));
            tell(build, 0, text);
        }
        if (build->idle(build->idle_context) != 0) {
            build->user_stopped = 1;
            build_stop(build, requests > 0);
            requests++;
        }
    }
}


int
build_stop(struct build *build, int force)
{
    if (build->state != BUILD_RUNNING || build->job == 0) {
        return 0;
    }

    return jobs_stop(&build->jobs, build->job, force) == 0;
}


/* Running a command to its end. */

struct run_state {
    struct linestore *lines;
    int failed;
    int done;
    struct job_result result;
};


static void
run_output(void *context, int id, const char *data, size_t length)
{
    struct run_state *run = context;

    LMSB_UNUSED(id);
    if (lines_feed(run->lines, data, length) < 0) {
        run->failed = 1;
    }
}


static void
run_done(void *context, int id, const struct job_result *result)
{
    struct run_state *run = context;

    LMSB_UNUSED(id);
    run->result = *result;
    run->done = 1;
}


int
build_run(const char *command, const char *directory, size_t limit,
          struct linestore *lines, int *status, char *message, size_t size)
{
    static const char *const environment[] = {
        "LC_MESSAGES=C", "TERM=dumb", NULL
    };
    struct jobs jobs;
    struct job_spec spec;
    struct run_state run;

    lines_clear(lines);
    memset(&run, 0, sizeof run);
    run.lines = lines;
    memset(&spec, 0, sizeof spec);
    spec.shell = command;
    spec.directory = directory;
    spec.env = environment;
    spec.limit = limit != 0 ? limit : RUN_LIMIT;
    spec.output = run_output;
    spec.done = run_done;
    spec.context = &run;
    jobs_init(&jobs);
    if (jobs_start(&jobs, &spec, message, size) == 0) {
        return 1;
    }
    while (run.done == 0) {
        jobs_poll(&jobs, -1);
    }
    if (lines_finish(lines) < 0 || run.failed != 0) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    *status = run.result.status + (run.result.signaled != 0 ? 256 : 0);

    return 0;
}
