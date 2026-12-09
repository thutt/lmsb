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


#define _XOPEN_SOURCE 700

#include "remdir.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The script which lists a directory, with "d=DIRECTORY" in front.  Each entry
 * is two texts ended by a zero byte: the facts (type, mode in octal, owner,
 * size, time, and the target of a link, separated by tabs) and then the name,
 * so that a name may hold any byte but the zero.
 */
static const char list_tail[] =
    "if [ ! -d \"$d\" ]; then\n"
    "  if [ -e \"$d\" ]; then echo \"Not a directory\" >&2;\n"
    "  else echo \"No such file or directory\" >&2; fi\n"
    "  exit 3\n"
    "fi\n"
    "if find \"$d\" -maxdepth 0 -printf \"\" >/dev/null 2>&1; then\n"
    "  find \"$d/.\" -mindepth 1 -maxdepth 1 -printf "
    "'%y\\t%m\\t%u\\t%s\\t%T@\\t%l\\0%f\\0'\n"
    "else\n"
    "  ls -A1p \"$d\" | while IFS= read -r n; do\n"
    "    case \"$n\" in */) t=d; n=${n%/};; *) t=-;; esac\n"
    "    printf '%s\\t0\\t?\\t0\\t0\\t\\0%s\\0' \"$t\" \"$n\"\n"
    "  done\n"
    "fi\n";

/* The script which tells the facts about one name, with "p=NAME" in front:
 * the same two texts and then the type of what the name leads to. */
static const char stat_tail[] =
    "if ! [ -e \"$p\" ] && ! [ -L \"$p\" ]; then\n"
    "  echo \"No such file or directory\" >&2\n"
    "  exit 3\n"
    "fi\n"
    "if find \"$p\" -maxdepth 0 -printf \"\" >/dev/null 2>&1; then\n"
    "  find \"$p\" -maxdepth 0 -printf "
    "'%y\\t%m\\t%u\\t%s\\t%T@\\t%l\\0%f\\0'\n"
    "else\n"
    "  if [ -d \"$p\" ]; then t=d; else t=-; fi\n"
    "  printf '%s\\t0\\t?\\t0\\t0\\t\\0%s\\0' \"$t\" \"${p##*/}\"\n"
    "fi\n"
    "t=?\n"
    "if [ -d \"$p\" ]; then t=d; elif [ -e \"$p\" ]; then t=-; fi\n"
    "printf '%s' \"$t\"\n";

static struct net *current;


int
remdir_present(const char *path)
{
    return remote_is_name(path) != 0 || access(path, F_OK) == 0;
}


void
remdir_set_net(struct net *net)
{
    current = net;
}


int
remdir_ready(void)
{
    return current != NULL;
}


void
remdir_free(struct remdir *list)
{
    free(list->entry);
    list->entry = NULL;
    list->count = 0;
}


size_t
remdir_prefix(const char *name)
{
    const char *colon;

    if (remote_is_name(name) == 0) {
        return 0;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        return 0;
    }

    return conv_size(colon - name) + 1;
}


int
remdir_expand(const char *name, char *out, size_t size, char *message,
              size_t message_size)
{
    if (current == NULL) {
        snprintf(message, message_size, "%s: remote directories are not "
                 "available.", name);

        return 1;
    }

    return remote_expand(current, name, out, size, message, message_size);
}


/* Split a remote name; returns nonzero with a sentence if it is not good. */
static int
split(const char *name, char *host, size_t host_size, char *path,
      size_t path_size, char *message, size_t size)
{
    if (current == NULL) {
        snprintf(message, size, "%s: remote directories are not available.",
                 name);

        return 1;
    }

    return remote_parse(name, host, host_size, path, path_size, message,
                        size);
}


/* A script with a variable set to a quoted path, and a tail.  Returns a block
 * from malloc, or NULL when memory is short or the path is too long. */
static char *
make_script(const char *variable, const char *path, const char *tail)
{
    char quoted[PATH_MAX * 4 + 8];
    size_t size;
    char *script;

    if (net_quote(path, quoted, sizeof quoted) != 0) {
        return NULL;
    }
    size = strlen(remote_tilde_function()) + strlen(variable) * 2 +
        strlen(quoted) + strlen(tail) + 128;
    script = malloc(size);
    if (script == NULL) {
        return NULL;
    }
    snprintf(script, size, "%s%s=%s\n"
             "lmsb_tilde \"${%s}\" || { echo \"${lmsb_e}\" >&2; exit 3; }\n"
             "%s=${lmsb_r}\n%s", remote_tilde_function(), variable, quoted,
             variable, variable, tail);

    return script;
}


static mode_t
type_bits(char type)
{
    switch (type) {
    case 'd':
        return S_IFDIR;
    case 'l':
        return S_IFLNK;
    case 'c':
        return S_IFCHR;
    case 'b':
        return S_IFBLK;
    case 'p':
        return S_IFIFO;
    case 's':
        return S_IFSOCK;
    default:
        break;
    }

    return S_IFREG;
}


/* The next text of a record (up to the zero byte).  Returns NULL at the end of
 * the data. */
static const char *
next_text(const char *data, size_t length, size_t *at)
{
    const char *text = data + *at;
    size_t span;

    if (*at >= length) {
        return NULL;
    }
    span = strlen(text);
    *at += span + 1;

    return text;
}


/* Read the facts of an entry; "facts" is the first text of the record and
 * "name" the second.  Returns nonzero if the facts are not good. */
static int
parse_entry(const char *facts, const char *name, struct remdir_entry *entry)
{
    const char *field[5];
    const char *at = facts;
    size_t i;

    memset(entry, 0, sizeof *entry);
    for (i = 0; i < 5; i++) {
        const char *tab = strchr(at, '\t');

        if (tab == NULL) {
            return 1;
        }
        field[i] = at;
        at = tab + 1;
    }
    snprintf(entry->name, sizeof entry->name, "%s", name);
    entry->type = field[0][0] == 'f' ? '-' : field[0][0];
    entry->mode = type_bits(entry->type) |
        conv_uint(strtol(field[1], NULL, 8) & 07777);
    {
        size_t length = strcspn(field[2], "\t");

        if (length >= sizeof entry->owner) {
            length = sizeof entry->owner - 1;
        }
        memcpy(entry->owner, field[2], length);
        entry->owner[length] = '\0';
    }
    entry->size = strtoll(field[3], NULL, 10);
    entry->modified = strtoll(field[4], NULL, 10);
    snprintf(entry->target, sizeof entry->target, "%s", at);
    entry->known = field[2][0] != '?';

    return 0;
}


int
remdir_list(const char *name, struct remdir *list, char *message,
            size_t size)
{
    char host[HOST_MAX];
    char path[PATH_MAX];
    char *script;
    char *output = NULL;
    size_t length = 0;
    size_t at = 0;
    size_t capacity = 0;
    int status = 0;

    list->entry = NULL;
    list->count = 0;
    message[0] = '\0';
    if (split(name, host, sizeof host, path, sizeof path, message, size) !=
        0) {
        return 1;
    }
    script = make_script("d", path, list_tail);
    if (script == NULL) {
        snprintf(message, size, "%s: the path is too long.", name);

        return 1;
    }
    if (remote_exec(current, host, script, &output, &length, &status,
                    message, size) != 0) {
        free(script);

        return 1;
    }
    free(script);
    if (status != 0) {
        if (message[0] == '\0') {
            snprintf(message, size, "%s: cannot read the directory.", name);
        } else {
            char text[PATH_MAX + 512];

            snprintf(text, sizeof text, "%s: %.400s", name, message);
            snprintf(message, size, "%s", text);
        }
        free(output);

        return 1;
    }
    for (;;) {
        const char *facts = next_text(output, length, &at);
        const char *entry_name = facts != NULL ?
            next_text(output, length, &at) : NULL;

        if (entry_name == NULL) {
            break;
        }
        if (list->count == capacity) {
            size_t more = capacity == 0 ? 64 : capacity * 2;
            struct remdir_entry *bigger =
                realloc(list->entry, more * sizeof *bigger);

            if (bigger == NULL) {
                snprintf(message, size, "%s: out of memory.", name);
                remdir_free(list);
                free(output);

                return 1;
            }
            list->entry = bigger;
            capacity = more;
        }
        if (parse_entry(facts, entry_name, &list->entry[list->count]) == 0) {
            list->count++;
        }
    }
    free(output);

    return 0;
}


int
remdir_stat(const char *name, struct remdir_entry *entry, char *followed,
            char *message, size_t size)
{
    char host[HOST_MAX];
    char path[PATH_MAX];
    char *script;
    char *output = NULL;
    size_t length = 0;
    size_t at = 0;
    int status = 0;
    const char *facts;
    const char *entry_name;

    message[0] = '\0';
    *followed = '?';
    if (split(name, host, sizeof host, path, sizeof path, message, size) !=
        0) {
        return 1;
    }
    script = make_script("p", path, stat_tail);
    if (script == NULL) {
        snprintf(message, size, "%s: the path is too long.", name);

        return 1;
    }
    if (remote_exec(current, host, script, &output, &length, &status,
                    message, size) != 0) {
        free(script);

        return 1;
    }
    free(script);
    facts = status == 0 ? next_text(output, length, &at) : NULL;
    entry_name = facts != NULL ? next_text(output, length, &at) : NULL;
    if (entry_name == NULL || parse_entry(facts, entry_name, entry) != 0) {
        char text[PATH_MAX + 512];

        snprintf(text, sizeof text, "%s: %s", name, message[0] != '\0' ?
                 message : "no such file or directory");
        snprintf(message, size, "%s", text);
        free(output);

        return 1;
    }
    if (at < length) {
        *followed = output[at];
    }
    free(output);

    return 0;
}


static const char *
change_script(const char *kind)
{
    if (strcmp(kind, "rename") == 0) {
        return "if [ -e \"$t\" ] || [ -L \"$t\" ]; then\n"
               "  echo \"The target exists\" >&2; exit 3; fi\n"
               "mv -- \"$f\" \"$t\"\n";
    }
    if (strcmp(kind, "delete") == 0) {
        return "if [ -d \"$f\" ] && [ ! -L \"$f\" ]; then rmdir -- \"$f\";\n"
               "else rm -f -- \"$f\"; fi\n";
    }
    if (strcmp(kind, "delete-tree") == 0) {
        return "rm -rf -- \"$f\"\n";
    }
    if (strcmp(kind, "mkdir") == 0) {
        return "mkdir -p -- \"$f\"\n";
    }
    if (strcmp(kind, "chmod") == 0) {
        return "chmod \"$t\" -- \"$f\"\n";
    }
    if (strcmp(kind, "copy") == 0) {
        return "if [ -e \"$t\" ] || [ -L \"$t\" ]; then\n"
               "  echo \"The target exists\" >&2; exit 3; fi\n"
               "cp -pR -- \"$f\" \"$t\"\n";
    }

    return NULL;
}


int
remdir_change(const char *kind, const char *from, const char *to,
              char *message, size_t size)
{
    char host[HOST_MAX];
    char other[HOST_MAX];
    char path[PATH_MAX];
    char second[PATH_MAX];
    char quoted[PATH_MAX * 4 + 8];
    char *output = NULL;
    char *script;
    const char *tail = change_script(kind);
    size_t length = 0;
    size_t room;
    int status = 0;

    message[0] = '\0';
    if (tail == NULL) {
        snprintf(message, size, "%s: not a change.", kind);

        return 1;
    }
    if (split(from, host, sizeof host, path, sizeof path, message, size) !=
        0) {
        return 1;
    }
    second[0] = '\0';
    if (to != NULL && strcmp(kind, "chmod") == 0) {
        snprintf(second, sizeof second, "%s", to);
    } else if (to != NULL) {
        if (remote_parse(to, other, sizeof other, second, sizeof second,
                         message, size) != 0) {
            return 1;
        }
        if (strcmp(host, other) != 0) {
            snprintf(message, size, "The files are on two different "
                     "computers (%s and %s).", host, other);

            return 1;
        }
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", from);

        return 1;
    }
    room = strlen(remote_tilde_function()) + strlen(tail) + strlen(quoted) +
        sizeof second * 4 + 256;
    script = malloc(room);
    if (script == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    snprintf(script, room, "%sf=%s\n"
             "lmsb_tilde \"${f}\" || { echo \"${lmsb_e}\" >&2; exit 3; }\n"
             "f=${lmsb_r}\n", remote_tilde_function(), quoted);
    if (second[0] != '\0') {
        char more[PATH_MAX * 4 + 8];

        if (strcmp(kind, "chmod") == 0) {
            snprintf(more, sizeof more, "%s", second);
        } else if (net_quote(second, more, sizeof more) != 0) {
            free(script);
            snprintf(message, size, "%s: the path is too long.", to);

            return 1;
        }
        length = strlen(script);
        snprintf(script + length, room - length, "t=%s\n", more);
        if (strcmp(kind, "chmod") != 0) {
            length = strlen(script);
            snprintf(script + length, room - length,
                     "lmsb_tilde \"${t}\" || "
                     "{ echo \"${lmsb_e}\" >&2; exit 3; }\n"
                     "t=${lmsb_r}\n");
        }
    }
    length = strlen(script);
    snprintf(script + length, room - length, "%s", tail);
    if (remote_exec(current, host, script, &output, &length, &status,
                    message, size) != 0) {
        free(script);

        return 1;
    }
    free(script);
    free(output);
    if (status != 0) {
        char text[PATH_MAX + 512];

        snprintf(text, sizeof text, "%s: %s", from, message[0] != '\0' ?
                 message : "the change failed");
        snprintf(message, size, "%s", text);

        return 1;
    }

    return 0;
}


/* Whether the name starts with the text; with the case of the letters
 * ignored if asked. */
static int
starts_with(const char *name, const char *text, int fold)
{
    size_t length = strlen(text);
    size_t i;

    if (strlen(name) < length) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        char a = name[i];
        char b = text[i];

        if (fold != 0) {
            a = a >= 'A' && a <= 'Z' ? conv_char(a + 32) : a;
            b = b >= 'A' && b <= 'Z' ? conv_char(b + 32) : b;
        }
        if (a != b) {
            return 0;
        }
    }

    return 1;
}


static int
compare_names(const void *left, const void *right)
{
    char *const *a = left;
    char *const *b = right;

    return strcmp(*a, *b);
}


int
remdir_complete(void *context, const char *text, int dirs_only,
                int ignore_case, struct completion *completion)
{
    const char *slash = strrchr(text, '/');
    size_t prefix = slash != NULL ? conv_size(slash - text) + 1 : 0;
    const char *base = text + prefix;
    char directory[PATH_MAX * 2];
    struct remdir list;
    char message[NET_MESSAGE];
    size_t i;

    LMSB_UNUSED(context);
    completion->items = NULL;
    completion->count = 0;
    completion->fold = ignore_case != 0;

    /* A lone tilde completes to the home directory (the part after it is
     * listed when the person goes on). */
    if (remdir_prefix(text) != 0 &&
        strcmp(text + remdir_prefix(text), "~") == 0) {
        if (completion_add(completion, text, "/") != 0) {
            completion_free(completion);

            return 1;
        }

        return 0;
    }
    if (prefix == 0 || prefix >= sizeof directory ||
        prefix <= remdir_prefix(text)) {
        return 0;
    }
    memcpy(directory, text, prefix);
    directory[prefix] = '\0';
    if (remdir_list(directory, &list, message, sizeof message) != 0) {
        return 0;
    }
    for (i = 0; i < list.count; i++) {
        const struct remdir_entry *entry = &list.entry[i];
        char full[PATH_MAX * 3];
        int is_dir = entry->type == 'd';

        if (entry->name[0] == '.' && base[0] != '.') {
            continue;
        }
        if (starts_with(entry->name, base, ignore_case) == 0) {
            continue;
        }
        if (entry->type == 'l') {
            char followed = '?';
            struct remdir_entry ignored;
            char link[PATH_MAX * 3];

            snprintf(link, sizeof link, "%s%s", directory, entry->name);
            if (remdir_stat(link, &ignored, &followed, message,
                            sizeof message) == 0) {
                is_dir = followed == 'd';
            }
        }
        if (is_dir == 0 && dirs_only != 0) {
            continue;
        }
        snprintf(full, sizeof full, "%s%s", directory, entry->name);
        if (completion_add(completion, full, is_dir != 0 ? "/" : "") != 0) {
            completion_free(completion);
            remdir_free(&list);

            return 1;
        }
    }
    remdir_free(&list);
    if (completion->count > 1) {
        qsort(completion->items, completion->count,
              sizeof *completion->items, compare_names);
    }

    return 0;
}
