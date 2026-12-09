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

/* Remote files and the network jobs.  See remote.h. */

#define _POSIX_C_SOURCE 200809L

#include "remote.h"
#include "conv.h"
#include "unused.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define POLL_MS 20
#define REMOTE_PATH_MAX PATH_MAX
#define SCRIPT_MAX (PATH_MAX * 4 + 12288)

/* A shared connection which was not used for this long is taken to be gone,
 * so that the next job of the host goes alone (it may have to ask again). */
#define HOST_STALE_SECONDS 300

#define META_TAG "B-META "
#define NEW_TAG "B-NEW\n"
#define CHANGED_TAG "B-CHANGED"
#define ERROR_TAG "B-ERR "
#define NOTE_TAG "B-NOTE "
#define READ_ONLY_TAG "B-RO"

/*
 * The shell functions which tell and restore the settings of a file (item
 * C178).  They are put before the code of a script.  lm_settings sets lm_set
 * to "mode owner group links writable" of the file in its argument (the mode
 * has four octal digits, with setuid, setgid and sticky; owner and group are
 * numbers), or to nothing when no way to ask is there.  The way is stat in
 * the GNU form, stat in the BSD form, and ls -ld as the last resort.
 * lm_note adds a sentence to the notes which the save reports.  lm_restore
 * gives the new file in its first argument the owner, group, mode, ACL and
 * SELinux context of the old file (the second argument; it may be missing).
 */
static const char settings_functions[] =
    "lm_notes=\n"
    "lm_note()\n"
    "{\n"
    "    lm_notes=\"${lm_notes}${lm_notes:+; }${1}\"\n"
    "}\n"
    "lm_settings()\n"
    "{\n"
    "    lm_set=\n"
    "    lm_raw=$(stat -L -c '%a %u %g %h' \"${1}\" 2>/dev/null) ||\n"
    "    lm_raw=$(stat -L -f '%p %u %g %l' \"${1}\" 2>/dev/null) ||\n"
    "    lm_raw=$(ls -ldnL \"${1}\" 2>/dev/null | awk '{p=$1;"
    "o[0]=0;o[1]=0;o[2]=0;sp=0;for(i=1;i<=9;i++){c=substr(p,i+1,1);a=0;"
    "if(c==\"r\"){a=4}else if(c==\"w\"){a=2}else if(c==\"x\"||c==\"s\"||"
    "c==\"t\"){a=1};o[int((i-1)/3)]+=a;"
    "if(i==3&&(c==\"s\"||c==\"S\")){sp+=4};"
    "if(i==6&&(c==\"s\"||c==\"S\")){sp+=2};"
    "if(i==9&&(c==\"t\"||c==\"T\")){sp+=1}};"
    "print sp o[0] o[1] o[2] \" \" $3 \" \" $4 \" \" $2}') || lm_raw=\n"
    "    lm_arg=${1}\n"
    "    set -- ${lm_raw}\n"
    "    if [ ${#} -ne 4 ]; then return 0; fi\n"
    "    lm_mode=$(printf '%04o' $((0${1} & 07777))) || return 0\n"
    "    if [ -w \"${lm_arg}\" ]; then lm_w=1; else lm_w=0; fi\n"
    "    lm_set=\"${lm_mode} ${2} ${3} ${4} ${lm_w}\"\n"
    "}\n"
    "lm_restore()\n"
    "{\n"
    "    lm_t=${1}\n"
    "    lm_old=${2:-}\n"
    "    if [ -n \"${s_gid}\" ]; then\n"
    "        lm_settings \"${lm_t}\"\n"
    "        set -- ${lm_set}\n"
    "        if [ -n \"${s_uid}\" ] && [ \"${2:-}\" != \"${s_uid}\" ]; then\n"
    "            chown \"${s_uid}:${s_gid}\" \"${lm_t}\" 2>/dev/null ||\n"
    "                lm_note 'the owner could not be kept'\n"
    "        elif [ \"${3:-}\" != \"${s_gid}\" ]; then\n"
    "            chgrp \"${s_gid}\" \"${lm_t}\" 2>/dev/null ||\n"
    "                lm_note 'the group could not be kept'\n"
    "        fi\n"
    "    fi\n"
    "    if [ -n \"${lm_old}\" ] && command -v getfacl >/dev/null 2>&1 &&\n"
    "       command -v setfacl >/dev/null 2>&1 &&\n"
    "       getfacl -p \"${lm_old}\" 2>/dev/null |\n"
    "       grep '^\\(user\\|group\\):[^:][^:]*:' >/dev/null; then\n"
    "        getfacl -p \"${lm_old}\" 2>/dev/null |\n"
    "            setfacl --set-file=- \"${lm_t}\" 2>/dev/null ||\n"
    "            lm_note 'the ACL could not be kept'\n"
    "    fi\n"
    "    if [ -n \"${lm_old}\" ] && command -v chcon >/dev/null 2>&1 &&\n"
    "       [ -d /sys/fs/selinux ]; then\n"
    "        chcon --reference=\"${lm_old}\" \"${lm_t}\" 2>/dev/null ||\n"
    "            lm_note 'the SELinux context could not be kept'\n"
    "    fi\n"
    "    if [ -n \"${s_mode}\" ]; then\n"
    "        chmod \"${s_mode}\" \"${lm_t}\" 2>/dev/null ||\n"
    "            lm_note 'the mode could not be kept'\n"
    "    fi\n"
    "}\n";


/*
 * The shell function which expands a leading tilde of a path on the other
 * end, and nothing else (no command substitution, no variable, no pattern):
 * "~" and "~/x" are the home directory of the login user of the connection
 * (found with id), "~NAME" and "~NAME/x" the home directory of the user NAME
 * (found by the shell, through the password database).  The result is in
 * lmsb_r; with a failure the function returns 1 and lmsb_e holds the reason.
 * The text has no percent sign problem: it is given to the format of a script
 * as an argument.
 */
static const char tilde_fn[] =
    "lmsb_tilde()\n"
    "{\n"
    "    lmsb_r=${1}\n"
    "    case ${1} in\n"
    "    '~'*)\n"
    "        lmsb_n=${1#'~'}\n"
    "        lmsb_n=${lmsb_n%%/*}\n"
    "        lmsb_t=${1#\"~${lmsb_n}\"}\n"
    "        case ${lmsb_n} in\n"
    "        *[!A-Za-z0-9._-]*|-)\n"
    "            lmsb_e=\"${lmsb_n}: not a good user name\"\n"
    "            return 1;;\n"
    "        esac\n"
    "        if [ -z \"${lmsb_n}\" ]; then\n"
    "            lmsb_n=$(id -un 2>/dev/null) || lmsb_n=\n"
    "        fi\n"
    "        eval \"lmsb_h=~${lmsb_n}\"\n"
    "        case ${lmsb_h} in\n"
    "        ''|'~'*)\n"
    "            lmsb_e=\"unknown user ${lmsb_n}\"\n"
    "            return 1;;\n"
    "        esac\n"
    "        lmsb_h=${lmsb_h%/}\n"
    "        lmsb_r=${lmsb_h}${lmsb_t}\n"
    "        if [ -z \"${lmsb_r}\" ]; then lmsb_r=/; fi;;\n"
    "    esac\n"
    "    return 0\n"
    "}\n";

/* The script which reads a file: the first line says what there is. */
static const char read_script[] =
    "%s"
    "f=%s\n"
    "lmsb_tilde \"$f\" || { echo \"B-ERR $lmsb_e\"; exit 9; }\n"
    "f=$lmsb_r\n"
    "if [ -d \"$f\" ]; then echo 'B-ERR is a directory'; exit 9; fi\n"
    "if [ ! -e \"$f\" ]; then echo B-NEW; exit 0; fi\n"
    "if [ ! -f \"$f\" ]; then echo 'B-ERR not a regular file'; exit 9; fi\n"
    "m=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null) || exit 9\n"
    "lm_settings \"$f\"\n"
    "echo \"B-META $m $lm_set\"\n"
    "exec cat \"$f\"\n";

/* The script of the watch: the identity of a file and nothing else. */
static const char stat_script[] =
    "%s"
    "f=%s\n"
    "lmsb_tilde \"$f\" || { echo \"B-ERR $lmsb_e\"; exit 9; }\n"
    "f=$lmsb_r\n"
    "if [ ! -e \"$f\" ]; then echo B-NEW; exit 0; fi\n"
    "if [ ! -f \"$f\" ]; then echo 'B-ERR not a regular file'; exit 9; fi\n"
    "m=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null) || exit 9\n"
    "echo \"B-META $m\"\n";

/*
 * The block of the save script which finds the settings to give to the
 * file (item C178).  It sets s_mode, s_uid and s_gid (empty when not to be
 * set) and "inplace" (not zero: the file is written where it is, because a
 * new file by rename would change what the file is).  A file which the
 * login user may not write is refused here, before the transfer, unless
 * "anyway" is 1.  A new file has the mode of 0666 less the umask of this
 * end, and the group of the directory when the directory has the setgid bit.
 */
static const char save_settings[] =
    "d=$(dirname \"$f\")\n"
    "inplace=0; s_mode=; s_uid=; s_gid=\n"
    "if [ -e \"$f\" ]; then\n"
    "    if [ \"$anyway\" != 1 ] && [ ! -w \"$f\" ]; then\n"
    "        cat >/dev/null\n"
    "        echo 'B-RO the file is read only on the disk'; exit 6\n"
    "    fi\n"
    "    lm_settings \"$f\"\n"
    "    set -- $lm_set\n"
    "    s_mode=${1:-}; s_uid=${2:-}; s_gid=${3:-}; s_links=${4:-1}\n"
    "    if [ -z \"$s_mode\" ] && [ -n \"$rec\" ]; then\n"
    "        set -- $rec; s_mode=${1:-}; s_uid=${2:-}; s_gid=${3:-}\n"
    "    fi\n"
    "    me=$(id -u)\n"
    "    if [ \"$s_links\" -gt 1 ] 2>/dev/null; then\n"
    "        inplace=1\n"
    "        lm_note 'written in place, the file has other hard links'\n"
    "    elif [ -n \"$s_uid\" ] && [ \"$s_uid\" != \"$me\" ] &&\n"
    "         [ \"$me\" != 0 ]; then\n"
    "        inplace=1\n"
    "        lm_note 'written in place, the file belongs to another user'\n"
    "    fi\n"
    "else\n"
    "    s_mode=$(printf '%04o' $((0666 & ~0$(umask)))) || s_mode=\n"
    "    if [ -n \"$rec\" ]; then set -- $rec; s_mode=${1:-$s_mode}; fi\n"
    "    lm_settings \"$d\"\n"
    "    set -- $lm_set\n"
    "    s_dir=${1:-0000}\n"
    "    if [ $(( ${s_dir%???} & 2 )) -ne 0 ]; then s_gid=${3:-}; fi\n"
    "fi\n";


/* The script which writes a file from its standard input. */
static const char save_script[] =
    "%s"
    "f=%s\n"
    "lmsb_tilde \"$f\" || {\n"
    "    cat >/dev/null; echo \"B-ERR $lmsb_e\"; exit 9\n"
    "}\n"
    "f=$lmsb_r\n"
    "check=%d\n"
    "expect='%s'\n"
    "backup=%d\n"
    "rec='%s'\n"
    "anyway=%d\n"
    "f=$(readlink -f \"$f\" 2>/dev/null || printf '%%s' \"$f\")\n"
    "cur=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null || echo none)\n"
    "if [ \"$check\" = 1 ] && [ \"$cur\" != \"$expect\" ]; then\n"
    "    cat >/dev/null; echo B-CHANGED; exit 5\n"
    "fi\n"
    "if [ -d \"$f\" ]; then\n"
    "    cat >/dev/null; echo 'B-ERR is a directory'; exit 9\n"
    "fi\n"
    "%s"
    "if [ \"$inplace\" = 1 ]; then\n"
    "    if [ \"$backup\" = 1 ]; then\n"
    "        cp -p \"$f\" \"$f.bak\" || {\n"
    "            cat >/dev/null; echo 'B-ERR cannot make the backup'; exit 9\n"
    "        }\n"
    "    fi\n"
    "    if ! cat > \"$f\"; then\n"
    "        echo 'B-ERR cannot write the file'; exit 9\n"
    "    fi\n"
    "else\n"
    "    t=$(mktemp \"$d/.lmsb-save.XXXXXX\") || {\n"
    "        cat >/dev/null\n"
    "        echo 'B-ERR cannot make a temporary file'; exit 9\n"
    "    }\n"
    "    if [ -e \"$f\" ]; then\n"
    "        cp --preserve=all \"$f\" \"$t\" 2>/dev/null ||\n"
    "            cp -p \"$f\" \"$t\" 2>/dev/null ||\n"
    "            lm_note 'the attributes could not be copied'\n"
    "        chmod u+w \"$t\" 2>/dev/null\n"
    "    fi\n"
    "    if ! cat > \"$t\"; then\n"
    "        rm -f \"$t\"; echo 'B-ERR cannot write the file'; exit 9\n"
    "    fi\n"
    "    lm_restore \"$t\" \"$(if [ -e \"$f\" ]; then echo \"$f\"; fi)\"\n"
    "    if [ \"$backup\" = 1 ] && [ -e \"$f\" ]; then\n"
    "        cp -p \"$f\" \"$f.bak\" || {\n"
    "            rm -f \"$t\"; echo 'B-ERR cannot make the backup'; exit 9\n"
    "        }\n"
    "    fi\n"
    "    mv -f \"$t\" \"$f\" || {\n"
    "        rm -f \"$t\"; echo 'B-ERR cannot rename the file'; exit 9\n"
    "    }\n"
    "fi\n"
    "m=$(stat -L -c '%%s %%Y' \"$f\" 2>/dev/null || "
    "stat -L -f '%%z %%m' \"$f\" 2>/dev/null) || m='0 0'\n"
    "echo \"B-META $m\"\n"
    "if [ -n \"$lm_notes\" ]; then echo \"B-NOTE $lm_notes\"; fi\n";


/* ---- Small helpers ---- */

static void
tell(struct net *net, int is_error, const char *text)
{
    if (net->message != NULL) {
        net->message(net->context, is_error, text);
    }
}


int
net_have_program(const char *name)
{
    const char *path = getenv("PATH");
    const char *start;
    char candidate[PATH_MAX];

    if (path == NULL) {
        path = "/usr/bin:/bin";
    }
    start = path;
    while (1) {
        const char *end = strchr(start, ':');
        size_t length = end != NULL ? conv_size(end - start) : strlen(start);

        if (length == 0) {
            snprintf(candidate, sizeof candidate, "./%s", name);
        } else if (length + strlen(name) + 2 <= sizeof candidate) {
            memcpy(candidate, start, length);
            candidate[length] = '/';
            strcpy(candidate + length + 1, name);
        } else {
            candidate[0] = '\0';
        }
        if (candidate[0] != '\0' && access(candidate, X_OK) == 0) {
            struct stat info;

            if (stat(candidate, &info) == 0 && S_ISREG(info.st_mode) != 0) {
                return 1;
            }
        }
        if (end == NULL) {
            break;
        }
        start = end + 1;
    }

    return 0;
}


int
net_quote(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    if (size < 3) {
        return 1;
    }
    out[used] = '\'';
    used++;
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\'') {
            if (used + 5 >= size) {
                return 1;
            }
            memcpy(out + used, "'\\''", 4);
            used += 4;
        } else {
            if (used + 2 >= size) {
                return 1;
            }
            out[used] = text[i];
            used++;
        }
    }
    out[used] = '\'';
    used++;
    out[used] = '\0';

    return 0;
}


/* Make a new file with mode 0600 in the temporary directory. */
static int
make_temp(char *path, size_t size)
{
    const char *base = getenv("TMPDIR");
    int fd;
    int n;

    if (base == NULL || base[0] == '\0') {
        base = "/tmp";
    }
    n = snprintf(path, size, "%s/lmsb-net-XXXXXX", base);
    if (n < 0 || conv_size(n) >= size) {
        path[0] = '\0';

        return -1;
    }
    fd = mkstemp(path);
    if (fd < 0) {
        path[0] = '\0';

        return -1;
    }
    if (fchmod(fd, 0600) != 0) {
        close(fd);
        unlink(path);
        path[0] = '\0';

        return -1;
    }

    return fd;
}


int
net_make_private(const char *bytes, size_t length, char *path, size_t size)
{
    int fd = make_temp(path, size);
    size_t done = 0;

    if (fd < 0) {
        return 1;
    }
    while (done < length) {
        ssize_t n = write(fd, bytes + done, length - done);

        if (n <= 0) {
            close(fd);
            unlink(path);
            path[0] = '\0';

            return 1;
        }
        done += conv_size(n);
    }
    if (close(fd) != 0) {
        unlink(path);

        return 1;
    }

    return 0;
}


static int
op_append(struct net_op *op, const char *bytes, size_t length)
{
    if (op->length + length + 1 > op->capacity) {
        size_t wanted = op->capacity != 0 ? op->capacity : 1024;
        char *grown;

        while (wanted < op->length + length + 1) {
            wanted *= 2;
        }
        grown = realloc(op->data, wanted);
        if (grown == NULL) {
            return 1;
        }
        op->data = grown;
        op->capacity = wanted;
    }
    memcpy(op->data + op->length, bytes, length);
    op->length += length;
    op->data[op->length] = '\0';

    return 0;
}


/* Keep the last bytes of the error output of a job (apart from its text). */
static void
op_error_output(void *context, int id, const char *data, size_t length)
{
    struct net_op *op = context;
    size_t room = sizeof op->error - 1;

    LMSB_UNUSED(id);
    if (length >= room) {
        data += length - room;
        length = room;
        op->error_length = 0;
    } else if (op->error_length + length > room) {
        size_t drop = op->error_length + length - room;

        memmove(op->error, op->error + drop, op->error_length - drop);
        op->error_length -= drop;
    }
    memcpy(op->error + op->error_length, data, length);
    op->error_length += length;
    op->error[op->error_length] = '\0';
}


/* ---- The jobs which wait, and the hosts ---- */

static void
op_output(void *context, int id, const char *data, size_t length);

static void
op_done(void *context, int id, const struct job_result *result);

static void
tell_op(struct net_op *op, int is_error, const char *text);


static void
op_release(struct net_op *op)
{
    struct net_op **at = &op->net->ops;

    while (*at != NULL && *at != op) {
        at = &(*at)->next;
    }
    if (*at == op) {
        *at = op->next;
    }
    if (op->secret_file[0] != '\0') {
        unlink(op->secret_file);
    }
    if (op->data_file[0] != '\0') {
        unlink(op->data_file);
    }
    free(op->data);
    free(op->line);
    free(op);
}


static struct net_host *
host_find(struct net *net, const char *name, int create)
{
    struct net_host *free_slot = NULL;
    size_t i;

    for (i = 0; i < NET_HOSTS; i++) {
        struct net_host *host = &net->host[i];

        if (host->name[0] != '\0' && strcmp(host->name, name) == 0) {
            return host;
        }
        if (host->name[0] == '\0' && free_slot == NULL) {
            free_slot = host;
        }
    }
    if (create == 0) {
        return NULL;
    }
    if (free_slot == NULL) {
        free_slot = &net->host[net->host_next % NET_HOSTS];
        net->host_next++;
    }
    memset(free_slot, 0, sizeof *free_slot);
    snprintf(free_slot->name, sizeof free_slot->name, "%s", name);

    return free_slot;
}


static size_t
count_running(const struct net *net)
{
    const struct net_op *op;
    size_t count = 0;

    for (op = net->ops; op != NULL; op = op->next) {
        if (op->state == OP_RUNNING) {
            count++;
        }
    }

    return count;
}


static size_t
count_waiting(const struct net *net)
{
    const struct net_op *op;
    size_t count = 0;

    for (op = net->ops; op != NULL; op = op->next) {
        if (op->state == OP_WAITING) {
            count++;
        }
    }

    return count;
}


/* Whether a job of the host is running now. */
static int
host_busy(const struct net *net, const char *name)
{
    const struct net_op *op;

    for (op = net->ops; op != NULL; op = op->next) {
        if (op->state == OP_RUNNING && strcmp(op->host, name) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Whether the job may start now: its host is not being connected by another
 * job (the question of ssh is asked once, by one job, and the others wait for
 * the shared connection), and a save of the same file is not running. */
static int
op_may_start(struct net *net, const struct net_op *op)
{
    const struct net_op *other;

    if (op->host[0] != '\0' && op->kind != NET_REMOTE_WATCH) {
        struct net_host *host = host_find(net, op->host, 1);

        if (host->state == HOST_UP &&
            time(NULL) - host->last > HOST_STALE_SECONDS &&
            host_busy(net, op->host) == 0) {
            host->state = HOST_DOWN;
        }
        if (host->state == HOST_CONNECTING) {
            return 0;
        }
    }
    if (op->kind == NET_REMOTE_SAVE) {
        for (other = net->ops; other != NULL; other = other->next) {
            if (other != op && other->state == OP_RUNNING &&
                other->kind == NET_REMOTE_SAVE &&
                strcmp(other->label, op->label) == 0) {
                return 0;
            }
        }
    }

    return 1;
}


/* The environment which makes ssh ask through the program of lmsb. */
struct ask_env {
    char helper[PATH_MAX + 32];
    char socket[PATH_MAX + 32];
    char tag[ASKPASS_TAG + 32];
    const char *list[5];
};


static void
ask_env_make(const struct net *net, const struct net_op *op,
             struct ask_env *env)
{
    snprintf(env->helper, sizeof env->helper, "SSH_ASKPASS=%s", net->helper);
    snprintf(env->socket, sizeof env->socket, "LMSB_ASKPASS_SOCKET=%s",
             askpass_socket(net->askpass));
    snprintf(env->tag, sizeof env->tag, "LMSB_ASKPASS_TAG=%s", op->tag);
    env->list[0] = env->helper;
    env->list[1] = "SSH_ASKPASS_REQUIRE=force";
    env->list[2] = env->socket;
    env->list[3] = env->tag;
    env->list[4] = NULL;
}


/* Start the job of a waiting op.  Returns zero when it runs.  On a failure
 * the op is released, unless it was just submitted: then it is marked and the
 * caller of the submit reports the message. */
static int
op_start(struct net_op *op)
{
    struct net *net = op->net;
    struct job_spec spec;
    struct ask_env env;
    struct net_host *host = op->host[0] != '\0' ?
        host_find(net, op->host, 1) : NULL;
    char text[NET_MESSAGE];
    char *made = NULL;
    const char *line = op->line;
    int connector = 0;

    text[0] = '\0';
    if (host != NULL && op->kind != NET_REMOTE_WATCH &&
        host->state != HOST_UP) {
        host->state = HOST_CONNECTING;
        connector = 1;
    }
    if (op->make_line != NULL) {
        made = op->make_line(op, text, sizeof text);
        line = made;
    }
    if (line == NULL) {
        goto failed;
    }
    memset(&spec, 0, sizeof spec);
    spec.shell = line;
    spec.output = op_output;
    if (op->host[0] != '\0') {
        spec.limit = SIZE_MAX;
        spec.error_output = op_error_output;
        if (net->askpass != NULL && host != NULL) {
            ask_env_make(net, op, &env);
            spec.env = env.list;
            host->used = 1;
        }
    }
    spec.done = op_done;
    spec.context = op;
    op->job = jobs_start(&net->jobs, &spec, text, sizeof text);
    free(made);
    if (op->job == 0) {
        made = NULL;
        goto failed;
    }
    op->connector = connector;
    op->state = OP_RUNNING;

    return 0;

failed:
    free(made);
    if (connector != 0) {
        host->state = HOST_DOWN;
    }
    if (op->kind == NET_REMOTE_EXEC) {
        op->state = OP_DEAD;
        op->failed = 1;
        op->finished = 1;
        snprintf(op->reason, sizeof op->reason, "%.200s", text);
        if (op->detached != 0) {
            op_release(op);
        }
    } else if (op->submitting != 0) {
        op->state = OP_DEAD;
        snprintf(op->error, sizeof op->error, "%.1000s", text);
    } else {
        tell_op(op, 1, text);
        op_release(op);
    }

    return 1;
}


/* Start the jobs which wait, in the order in which they came, as far as the
 * limits allow. */
static void
net_pump(struct net *net)
{
    struct net_op *op = net->ops;

    while (op != NULL) {
        struct net_op *next = op->next;

        if (op->state == OP_WAITING && op_may_start(net, op) != 0) {
            if (count_running(net) >= NET_OPS) {
                break;
            }
            op_start(op);
        }
        op = next;
    }
}


/* Put a job in the queue (the jobs of a host and the limit of NET_OPS decide
 * when it runs) and start what can be started.  Returns zero, or nonzero with
 * a sentence in "message" (the job is then released). */
static int
op_submit(struct net_op *op, const char *shell, char *message, size_t size)
{
    struct net *net = op->net;

    if (shell != NULL) {
        size_t length = strlen(shell) + 1;

        op->line = malloc(length);
        if (op->line == NULL) {
            snprintf(message, size, "Out of memory.");
            op_release(op);

            return 1;
        }
        memcpy(op->line, shell, length);
    }
    snprintf(op->tag, sizeof op->tag, "lmsb-%lu", net->serial);
    net->serial++;
    op->state = OP_WAITING;
    op->submitting = 1;
    net_pump(net);
    op->submitting = 0;
    if (op->state == OP_DEAD) {
        snprintf(message, size, "%s", op->error);
        op_release(op);

        return 1;
    }

    return 0;
}


/* The last line of the text which is not empty and not a marker, for the
 * message of a failure. */
static void
last_line(const char *text, size_t length, char *out, size_t size)
{
    size_t end = length;
    size_t start;

    out[0] = '\0';
    while (end > 0) {
        while (end > 0 && (text[end - 1] == '\n' || text[end - 1] == '\r')) {
            end--;
        }
        start = end;
        while (start > 0 && text[start - 1] != '\n') {
            start--;
        }
        if (end > start && strncmp(text + start, META_TAG, 7) != 0) {
            size_t n = end - start;

            if (strncmp(text + start, ERROR_TAG, 6) == 0) {
                start += 6;
                n -= 6;
            }
            if (n >= size) {
                n = size - 1;
            }
            memcpy(out, text + start, n);
            out[n] = '\0';

            return;
        }
        end = start;
    }
}


/* The reason of a failed job: the last line of its text, or if there is none
 * the last line of its error output. */
static void
failure_reason(const struct net_op *op, char *reason, size_t size)
{
    last_line(op->data != NULL ? op->data : "", op->length, reason, size);
    if (reason[0] == '\0') {
        last_line(op->error, op->error_length, reason, size);
    }
}


/* ---- The jobs ---- */

static const struct file_backend *
select_backend(void *context, const char *name);


void
net_init(struct net *net, struct buffer *buffer, struct file *file,
         net_message_fn message, net_loaded_fn loaded, void *context)
{
    memset(net, 0, sizeof *net);
    jobs_init(&net->jobs);
    net->buffer = buffer;
    net->file = file;
    net->message = message;
    net->loaded = loaded;
    net->context = context;
    file_set_backend_hook(select_backend, net);
    net->hooked = 1;
}


static const struct file_backend *
select_backend(void *context, const char *name)
{
    LMSB_UNUSED(context);
    if (remote_is_name(name) != 0) {
        return remote_backend();
    }

    return NULL;
}


void
net_set_buffers(struct net *net, const struct net_buffers *buffers)
{
    if (buffers == NULL) {
        net->buffers = NULL;

        return;
    }
    net->own = *buffers;
    net->buffers = &net->own;
}


void
net_set_askpass(struct net *net, struct askpass *askpass, const char *helper)
{
    net->askpass = NULL;
    net->helper[0] = '\0';
    if (askpass != NULL && helper != NULL && helper[0] == '/' &&
        strlen(helper) < sizeof net->helper &&
        access(helper, X_OK) == 0 &&
        askpass_directory(askpass)[0] != '\0') {
        snprintf(net->helper, sizeof net->helper, "%s", helper);
        net->askpass = askpass;
    }
}


/* One process which closes the shared connection of a host: the buffers
 * which its argument vector points to. */
struct close_job {
    char control[PATH_MAX * 2];
    char config[PATH_MAX];
    char host[HOST_MAX];
    const char *argv[12];
};


/* Close the shared connections (ssh -O exit), one process for each host which
 * was used, all at once, and wait a few seconds for them. */
static void
close_masters(struct net *net)
{
    struct close_job *jobs;
    struct jobs runner;
    const char *config = getenv("LMSB_SSH_CONFIG");
    size_t count = 0;
    size_t i;
    int waited;

    if (net->askpass == NULL) {
        return;
    }
    jobs = calloc(NET_HOSTS, sizeof *jobs);
    if (jobs == NULL) {
        return;
    }
    jobs_init(&runner);
    for (i = 0; i < NET_HOSTS; i++) {
        struct close_job *job = &jobs[count];
        struct job_spec spec;
        char error[128];
        size_t n = 0;

        if (net->host[i].used == 0) {
            continue;
        }
        snprintf(job->control, sizeof job->control, "ControlPath=%s/m-%%C",
                 askpass_directory(net->askpass));
        snprintf(job->host, sizeof job->host, "%s", net->host[i].name);
        job->argv[n++] = "ssh";
        job->argv[n++] = "-O";
        job->argv[n++] = "exit";
        job->argv[n++] = "-o";
        job->argv[n++] = job->control;
        if (config != NULL && config[0] != '\0') {
            snprintf(job->config, sizeof job->config, "%s", config);
            job->argv[n++] = "-F";
            job->argv[n++] = job->config;
        }
        job->argv[n++] = "--";
        job->argv[n++] = job->host;
        job->argv[n] = NULL;
        memset(&spec, 0, sizeof spec);
        spec.argv = job->argv;
        if (jobs_start(&runner, &spec, error, sizeof error) != 0) {
            count++;
        }
    }
    for (waited = 0; waited < 200 && jobs_active(&runner) != 0; waited++) {
        jobs_poll(&runner, 25);
    }
    jobs_free(&runner);
    free(jobs);
}


void
net_free(struct net *net)
{
    jobs_free(&net->jobs);
    while (net->ops != NULL) {
        op_release(net->ops);
    }
    close_masters(net);
    if (net->hooked != 0) {
        file_set_backend_hook(NULL, NULL);
        net->hooked = 0;
    }
}


size_t
net_active(const struct net *net)
{
    return jobs_active(&net->jobs) + count_waiting(net);
}


void
net_poll(struct net *net)
{
    if (net->askpass != NULL) {
        askpass_poll(net->askpass);
    }
    jobs_poll(&net->jobs, 0);
    net_pump(net);
}


int
net_wait_ms(const struct net *net)
{
    return jobs_active(&net->jobs) != 0 || count_waiting(net) != 0 ?
        POLL_MS : -1;
}


void
net_wait(struct net *net)
{
    while (net_active(net) != 0) {
        if (net->askpass != NULL) {
            askpass_poll(net->askpass);
        }
        if (jobs_active(&net->jobs) != 0) {
            jobs_poll(&net->jobs, net->askpass != NULL ? POLL_MS : -1);
        }
        net_pump(net);
        if (jobs_active(&net->jobs) == 0 && count_waiting(net) != 0) {
            break;
        }
    }
}


void
net_finish(struct net *net)
{
    while (net_active(net) != 0) {
        if (net->pump != NULL) {
            if (net->pump(net->pump_context) == 0) {
                return;
            }
        } else {
            net_wait(net);

            return;
        }
    }
}


int
net_take_watch_ready(struct net *net)
{
    int ready = net->watch_ready;

    net->watch_ready = 0;

    return ready;
}


void
net_restore_view(struct net *net, size_t line, size_t column)
{
    net->restore = 1;
    net->restore_line = line;
    net->restore_column = column;
}


struct net_op *
net_op_new(struct net *net, enum net_kind kind, const char *label)
{
    struct net_op *op = calloc(1, sizeof *op);
    struct net_op **at = &net->ops;

    if (op == NULL) {
        return NULL;
    }
    op->net = net;
    op->kind = kind;
    op->file = net->file;
    op->changes = buffer_change_count(net->buffer);
    snprintf(op->label, sizeof op->label, "%s", label);
    while (*at != NULL) {
        at = &(*at)->next;
    }
    *at = op;

    return op;
}


static void
op_output(void *context, int id, const char *data, size_t length)
{
    struct net_op *op = context;

    LMSB_UNUSED(id);
    if (op->memory_failed == 0 && op_append(op, data, length) != 0) {
        op->memory_failed = 1;
    }
}


/* The buffer and file which a job serves.  Returns nonzero if the buffer is
 * gone. */
static int
op_buffer(const struct net_op *op, struct buffer **buffer,
          struct file **file)
{
    const struct net *net = op->net;

    if (net->buffers == NULL) {
        *buffer = net->buffer;
        *file = op->file;

        return 0;
    }

    return net->buffers->lookup(net->buffers->context, op->target, buffer,
                                file);
}


/* Make a job serve the buffer which owns a file (with the table of buffers;
 * without it the job serves the one fixed buffer already). */
static void
op_set_target(struct net_op *op, const struct file *file)
{
    const struct net_buffers *hooks = op->net->buffers;
    struct buffer *buffer;
    struct file *found;

    if (hooks == NULL) {
        return;
    }
    op->target = hooks->owner(hooks->context, file);
    if (op_buffer(op, &buffer, &found) == 0) {
        op->changes = buffer_change_count(buffer);
    }
}


/* Whether the text of a job goes into a new buffer of its own. */
static int
op_is_text(const struct net_op *op)
{
    return op->kind == NET_URL || op->kind == NET_MAIL_LIST ||
        op->kind == NET_MAIL_FETCH;
}


/*
 * Put a text which arrived into its buffer.  Returns zero when it is there.
 * The text of a remote file goes into the buffer which was made for it; the
 * text of a URL or a message goes into a new scratch buffer which is shown.
 * The file of the buffer is left in op->file.
 */
static int
install_text(struct net_op *op, const char *bytes, size_t length)
{
    struct net *net = op->net;
    const struct net_buffers *hooks = net->buffers;
    struct buffer *buffer;
    struct file *file;
    char text[NET_MESSAGE];

    if (hooks != NULL && op_is_text(op) != 0) {
        op->target = hooks->create(hooks->context, op->label);
        if (op->target == 0) {
            snprintf(text, sizeof text, "%s: out of memory or too many "
                     "buffers.", op->label);
            tell(net, 1, text);

            return 1;
        }
    }
    if (op_buffer(op, &buffer, &file) != 0) {
        snprintf(text, sizeof text, "The buffer of %s was closed while it "
                 "was read; the text was not loaded.", op->label);
        tell(net, 1, text);

        return 1;
    }
    if (buffer_load_bytes(buffer, bytes, length) != 0) {
        snprintf(text, sizeof text, "%s: out of memory.", op->label);
        tell(net, 1, text);

        return 1;
    }
    op->file = file;
    if (hooks != NULL) {
        if (op_is_text(op) != 0) {
            hooks->show(hooks->context, op->target);
        }
        hooks->loaded(hooks->context, op->target);
        if (op->restore != 0 && hooks->restore != NULL) {
            hooks->restore(hooks->context, op->target, op->restore_line,
                           op->restore_column);
        }
    } else if (net->loaded != NULL) {
        net->loaded(net->context);
    }

    return 0;
}


/* Keep the name and the identity of a remote file in the file. */
static int
adopt_file(struct file *file, struct net *net, const char *name, int exists,
           unsigned long size, long modified)
{
    size_t length = strlen(name) + 1;
    char *copy = malloc(length);

    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, name, length);
    free(file->path);
    file->path = copy;
    memset(&file->identity, 0, sizeof file->identity);
    file->identity.exists = exists;
    file->identity.size = conv_i64(size);
    file->identity.modified.tv_sec = modified;
    file->saved_once = 0;
    file->backend = remote_backend();
    file->backend_context = net;

    return 0;
}


/* Read "B-META size mtime" at the start of the data.  Returns the length of
 * the line (with its line feed), or zero if it is not there. */
static size_t
parse_meta(const char *data, size_t length, unsigned long *size, long *time)
{
    const char *end = memchr(data, '\n', length);
    char line[160];
    size_t n;

    if (end == NULL || strncmp(data, META_TAG, 7) != 0) {
        return 0;
    }
    n = conv_size(end - data);
    if (n >= sizeof line) {
        return 0;
    }
    memcpy(line, data, n);
    line[n] = '\0';
    if (sscanf(line, "B-META %lu %ld", size, time) != 2) {
        return 0;
    }

    return n + 1;
}


/* The settings which the read script tells after the size and the time on
 * the line "B-META" (item C178): the mode, the owner, the group, the number
 * of links and whether the login user may write the file.  They go into the
 * identity of the file.  Without them (the other end could not tell) the
 * identity says so and the file is taken to be writable. */
static void
parse_settings(const char *data, size_t length, struct file_identity *id)
{
    const char *end = memchr(data, '\n', length);
    char line[160];
    unsigned long size;
    long time;
    unsigned long links;
    unsigned mode;
    unsigned long owner;
    unsigned long group;
    int writable;
    size_t n;

    id->settings = 0;
    id->mode = 0;
    id->owner = 0;
    id->group = 0;
    id->writable = 1;
    if (end == NULL) {
        return;
    }
    n = conv_size(end - data);
    if (n >= sizeof line) {
        return;
    }
    memcpy(line, data, n);
    line[n] = '\0';
    if (sscanf(line, "B-META %lu %ld %o %lu %lu %lu %d", &size, &time, &mode,
               &owner, &group, &links, &writable) != 7) {
        return;
    }
    id->settings = 1;
    id->mode = mode;
    id->owner = owner;
    id->group = group;
    id->writable = writable != 0;
}


/* A file which the login user may not write is shown read only, as a local
 * file is (src/files.c). */
static void
show_writable(struct net_op *op, int writable)
{
    struct buffer *buffer;
    struct file *file;

    if (op_buffer(op, &buffer, &file) == 0) {
        buffer_set_read_only(buffer, writable == 0);
    }
}


/* ---- The watch of the identity of a remote file ---- */

static struct net_watch *
watch_slot(struct net *net, int id, int create)
{
    struct net_watch *free_slot = NULL;
    size_t i;

    if (id == 0) {
        return NULL;
    }
    for (i = 0; i < NET_WATCH; i++) {
        if (net->watch[i].id == id) {
            return &net->watch[i];
        }
        if (net->watch[i].id == 0 && free_slot == NULL) {
            free_slot = &net->watch[i];
        }
    }
    if (create != 0 && free_slot != NULL) {
        memset(free_slot, 0, sizeof *free_slot);
        free_slot->id = id;

        return free_slot;
    }

    return NULL;
}


/* What the file is on the other end has changed by our own doing (a read or
 * a save): an answer of the watch which was asked before is not valid. */
static void
watch_invalidate(struct net *net, int id)
{
    struct net_watch *slot = watch_slot(net, id, 0);

    if (slot != NULL) {
        slot->epoch++;
        slot->have = 0;
        slot->fresh = 0;
    }
}


/* The answer of a watch job: "B-NEW" (no file), "B-META size time", or a
 * failure, which leaves the old answer out of date. */
static void
finish_watch(struct net_op *op, int failed)
{
    struct net *net = op->net;
    struct net_watch *slot = watch_slot(net, op->target, 0);
    unsigned long bytes = 0;
    long modified = 0;

    if (slot == NULL) {
        return;
    }
    slot->running = 0;
    if (op->epoch != slot->epoch || failed != 0) {
        return;
    }
    memset(&slot->answer, 0, sizeof slot->answer);
    if (op->data != NULL && strncmp(op->data, NEW_TAG, 5) == 0) {
        slot->missing = 1;
    } else if (op->data != NULL &&
               parse_meta(op->data, op->length, &bytes, &modified) != 0) {
        slot->missing = 0;
        slot->answer.exists = 1;
        slot->answer.size = conv_i64(bytes);
        slot->answer.modified.tv_sec = modified;
    } else {
        return;
    }
    slot->have = 1;
    slot->fresh = 1;
    net->watch_ready = 1;
}


/* A read which failed leaves a buffer which was made for it, and has no name
 * yet, with the name and no text: the session and the list of buffers still
 * know the file, and a save asks (the file is taken as new, so that a file
 * which is there has changed) before it replaces what is on the other end. */
static void
keep_name(struct net_op *op)
{
    struct buffer *buffer;
    struct file *file;

    if (op->kind == NET_REMOTE_OPEN && op_buffer(op, &buffer, &file) == 0 &&
        file->path == NULL && install_text(op, "", 0) == 0) {
        adopt_file(file, op->net, op->label, 0, 0, 0);
    }
}


static void
finish_open(struct net_op *op, int failed, char *text, size_t size)
{
    struct net *net = op->net;
    unsigned long bytes = 0;
    long modified = 0;
    size_t skip;

    watch_invalidate(net, op->target);
    if (failed != 0) {
        char reason[512];

        failure_reason(op, reason, sizeof reason);
        snprintf(text, size, "%s: %s", op->label,
                 reason[0] != '\0' ? reason : "the read failed");
        keep_name(op);
        tell(net, 1, text);

        return;
    }
    if (op->data != NULL && op->length >= 6 &&
        memcmp(op->data, NEW_TAG, 6) == 0) {
        if (install_text(op, "", 0) == 0 &&
            adopt_file(op->file, net, op->label, 0, 0, 0) == 0) {
            show_writable(op, 1);
            snprintf(text, size, "%s: new file.", op->label);
            tell(net, 0, text);
        }

        return;
    }
    skip = op->data != NULL ? parse_meta(op->data, op->length, &bytes,
                                         &modified) : 0;
    if (skip == 0 || op->length - skip != bytes) {
        snprintf(text, size, "%s: the file ended early or changed while it "
                 "was read.", op->label);
        tell(net, 1, text);

        return;
    }
    if (install_text(op, op->data + skip, op->length - skip) == 0) {
        if (adopt_file(op->file, net, op->label, 1, bytes, modified) != 0) {
            snprintf(text, size, "%s: out of memory.", op->label);
            tell(net, 1, text);

            return;
        }
        parse_settings(op->data, op->length, &op->file->identity);
        show_writable(op, op->file->identity.writable);
        snprintf(text, size, "Read %lu bytes from %s.", bytes, op->label);
        tell(net, 0, text);
    }
}


/* The message of a save which went well: the notes of the script (what it
 * could not keep of the settings of the file, or that it wrote the file in
 * place) follow the count, as in "Wrote 5 bytes to NAME; the group could
 * not be kept." */
static void
save_notes(const struct net_op *op, size_t skip, unsigned long bytes,
           char *text, size_t size)
{
    const char *note = NULL;
    const char *end;

    if (op->data != NULL && skip != 0 && skip < op->length) {
        note = strstr(op->data + skip, NOTE_TAG);
    }
    if (note == NULL) {
        snprintf(text, size, "Wrote %lu bytes to %s.", bytes, op->label);

        return;
    }
    note += strlen(NOTE_TAG);
    end = strchr(note, '\n');
    if (end == NULL) {
        end = note + strlen(note);
    }
    snprintf(text, size, "Wrote %lu bytes to %s; %.*s.", bytes, op->label,
             conv_int(end - note), note);
}


static void
finish_save(struct net_op *op, int failed, char *text, size_t size)
{
    struct net *net = op->net;
    struct buffer *buffer;
    struct file *file;
    unsigned long bytes = 0;
    long modified = 0;
    size_t skip;

    watch_invalidate(net, op->target);
    if (failed != 0 && op->data != NULL &&
        strstr(op->data, CHANGED_TAG) != NULL) {
        snprintf(text, size, "%s: the file was changed on the other computer "
                 "after it was read; not written.", op->label);
        tell(net, 1, text);

        return;
    }
    if (failed != 0 && op->data != NULL &&
        strstr(op->data, READ_ONLY_TAG) != NULL) {
        snprintf(text, size, "%s: the file is read only on the disk",
                 op->label);
        tell(net, 1, text);

        return;
    }
    if (failed != 0) {
        char reason[512];

        failure_reason(op, reason, sizeof reason);
        snprintf(text, size, "%s: %s", op->label,
                 reason[0] != '\0' ? reason : "the write failed");
        tell(net, 1, text);

        return;
    }
    skip = op->data != NULL ? parse_meta(op->data, op->length, &bytes,
                                         &modified) : 0;
    if (skip != 0 && op_buffer(op, &buffer, &file) == 0 &&
        file->path != NULL && file->backend == remote_backend() &&
        strcmp(file->path, op->label) == 0) {
        struct file_identity before = file->identity;

        memset(&file->identity, 0, sizeof file->identity);
        file->identity.exists = 1;
        file->identity.size = conv_i64(bytes);
        file->identity.modified.tv_sec = modified;
        file->identity.settings = before.settings;
        file->identity.mode = before.mode;
        file->identity.owner = before.owner;
        file->identity.group = before.group;
        file->identity.writable = before.settings != 0 ?
            before.writable : 1;
        file->saved_once = 1;
        if (buffer_change_count(buffer) == op->changes) {
            buffer_mark_saved(buffer);
        }
    }
    save_notes(op, skip, bytes, text, size);
    tell(net, 0, text);
}


static void
tell_op(struct net_op *op, int is_error, const char *text)
{
    if (op->kind != NET_REMOTE_WATCH) {
        tell(op->net, is_error, text);
    }
}


/* The jobs of a host which wait for its connection cannot run when the
 * connection failed (the host is down, or the person cancelled the
 * question): they end with the same reason, so that the question is not
 * asked again for each of them. */
static void
fail_waiting(struct net *net, const char *host, const char *reason)
{
    struct net_op *op = net->ops;

    while (op != NULL) {
        struct net_op *next = op->next;

        if (op->state == OP_WAITING && strcmp(op->host, host) == 0 &&
            op->kind == NET_REMOTE_EXEC) {
            op->state = OP_DEAD;
            op->failed = 1;
            op->finished = 1;
            snprintf(op->reason, sizeof op->reason, "%.200s", reason);
            if (op->detached != 0) {
                op_release(op);
            }
        } else if (op->state == OP_WAITING && strcmp(op->host, host) == 0) {
            char text[NET_MESSAGE];

            snprintf(text, sizeof text, "%s: %s", op->label, reason);
            tell_op(op, 1, text);
            if (op->kind == NET_REMOTE_WATCH) {
                struct net_watch *slot = watch_slot(net, op->target, 0);

                if (slot != NULL) {
                    slot->running = 0;
                }
            }
            op_release(op);
        }
        op = next;
    }
}


/* The end of a job of remote_exec: the caller waits for the result, so the job
 * is kept until the caller has read it (unless nobody waits any more). */
static void
exec_finish(struct net_op *op, const struct job_result *result, int link_down,
            int cancelled)
{
    struct net *net = op->net;
    struct net_host *host = host_find(net, op->host, 0);

    if (cancelled != 0 || link_down != 0) {
        op->failed = 1;
        if (cancelled != 0) {
            snprintf(op->reason, sizeof op->reason, "cancelled: the question "
                     "of ssh was not answered.");
        } else {
            failure_reason(op, op->reason, sizeof op->reason);
            if (op->reason[0] == '\0') {
                snprintf(op->reason, sizeof op->reason,
                         "the connection failed");
            }
        }
        if (host != NULL && op->connector != 0) {
            fail_waiting(net, op->host, op->reason);
        }
    } else if (op->memory_failed != 0) {
        op->failed = 1;
        snprintf(op->reason, sizeof op->reason, "out of memory");
    }
    op->status = result->status;
    op->state = OP_DEAD;
    op->finished = 1;
    if (op->detached != 0) {
        op_release(op);
    }
}


static void
op_done(void *context, int id, const struct job_result *result)
{
    struct net_op *op = context;
    struct net *net = op->net;
    char text[NET_MESSAGE];
    char reason[512];
    int failed = result->signaled != 0 || result->status != 0;
    int link_down = result->signaled != 0 || result->status == SSH_FAILED;
    int cancelled = 0;
    struct net_host *host = op->host[0] != '\0' ?
        host_find(net, op->host, 0) : NULL;

    LMSB_UNUSED(id);
    if (host != NULL) {
        if (link_down == 0 && op->kind != NET_REMOTE_WATCH) {
            host->state = HOST_UP;
            host->last = time(NULL);
        } else if (link_down != 0) {
            host->state = HOST_DOWN;
        } else {
            host->last = time(NULL);
        }
    }
    cancelled = failed != 0 && net->askpass != NULL &&
        askpass_was_cancelled(net->askpass, op->tag) != 0;
    if (op->kind == NET_REMOTE_EXEC) {
        exec_finish(op, result, failed != 0 && link_down != 0, cancelled);

        return;
    }
    if (cancelled != 0 || (failed != 0 && link_down != 0)) {
        if (cancelled != 0) {
            snprintf(reason, sizeof reason, "cancelled: the question of ssh "
                     "was not answered.");
        } else {
            failure_reason(op, reason, sizeof reason);
            if (reason[0] == '\0') {
                snprintf(reason, sizeof reason, "the connection failed");
            }
        }
        if (op->kind == NET_REMOTE_WATCH) {
            finish_watch(op, 1);
        } else {
            watch_invalidate(net, op->target);
            snprintf(text, sizeof text, "%s: %s", op->label, reason);
            keep_name(op);
            tell(net, 1, text);
        }
        if (host != NULL && op->connector != 0) {
            fail_waiting(net, op->host, reason);
        }
        op_release(op);

        return;
    }
    if (result->truncated != 0 || op->memory_failed != 0) {
        snprintf(text, sizeof text, "%s: the answer is too large or memory "
                 "is short.", op->label);
        tell_op(op, 1, text);
        op_release(op);

        return;
    }
    switch (op->kind) {
    case NET_REMOTE_OPEN:
        finish_open(op, failed, text, sizeof text);
        break;
    case NET_REMOTE_SAVE:
        finish_save(op, failed, text, sizeof text);
        break;
    case NET_REMOTE_WATCH:
        finish_watch(op, failed);
        break;
    case NET_URL:
    case NET_MAIL_LIST:
    case NET_MAIL_FETCH:
        if (failed != 0) {
            last_line(op->data != NULL ? op->data : "", op->length, reason,
                      sizeof reason);
            snprintf(text, sizeof text, "%s: %s", op->label,
                     reason[0] != '\0' ? reason : "the transfer failed");
            tell(net, 1, text);
        } else if (install_text(op, op->data != NULL ? op->data : "",
                                op->length) == 0) {
            snprintf(text, sizeof text, "Read %zu bytes from %s.", op->length,
                     op->label);
            tell(net, 0, text);
        }
        break;
    case NET_REMOTE_EXEC:
    case NET_FREE:
    default:
        break;
    }
    op_release(op);
}


void
net_op_drop(struct net_op *op)
{
    op_release(op);
}


int
net_op_run(struct net_op *op, const char *shell, char *message, size_t size)
{
    message[0] = '\0';

    return op_submit(op, shell, message, size);
}


/* ---- Names ---- */

int
remote_is_name(const char *name)
{
    return strncmp(name, "/ssh:", 5) == 0 && strchr(name + 5, ':') != NULL;
}


/* Whether a host is made of the characters which are safe in an ssh
 * command: no dash first, no blank, no quote. */
static int
host_is_safe(const char *host)
{
    size_t i;

    if (host[0] == '\0' || host[0] == '-' || host[0] == '@') {
        return 0;
    }
    for (i = 0; host[i] != '\0'; i++) {
        unsigned char c = conv_uchar(host[i]);

        if (isalnum(c) == 0 && c != '.' && c != '_' && c != '-' &&
            c != '@' && c != '+') {
            return 0;
        }
    }

    return 1;
}


int
remote_parse(const char *name, char *host, size_t host_size, char *path,
             size_t path_size, char *message, size_t message_size)
{
    const char *colon;
    size_t length;

    if (remote_is_name(name) == 0) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    length = conv_size(colon - (name + 5));
    if (length >= host_size || length >= HOST_MAX) {
        snprintf(message, message_size, "%s: the host name is too long.",
                 name);

        return 1;
    }
    memcpy(host, name + 5, length);
    host[length] = '\0';
    if (host_is_safe(host) == 0) {
        snprintf(message, message_size, "%s: the host is not good (letters, "
                 "digits and . _ - @ + only, no dash first).", name);

        return 1;
    }
    if (colon[1] == '\0' || strlen(colon + 1) >= path_size) {
        snprintf(message, message_size, "%s: there is no path, or it is too "
                 "long.", name);

        return 1;
    }
    snprintf(path, path_size, "%s", colon + 1);

    return 0;
}


/* Quote a text for a shell into a block from malloc.  Returns NULL if
 * memory is short. */
static char *
quote_alloc(const char *text)
{
    size_t size = strlen(text) * 4 + 8;
    char *out = malloc(size);

    if (out != NULL && net_quote(text, out, size) != 0) {
        free(out);
        out = NULL;
    }

    return out;
}


/* Add a text to a block from malloc which holds a line.  Returns nonzero if
 * memory is short. */
static int
line_add(char **line, size_t *used, size_t *capacity, const char *text)
{
    size_t length = strlen(text);

    if (*used + length + 1 > *capacity) {
        size_t wanted = *capacity != 0 ? *capacity : 256;
        char *grown;

        while (wanted < *used + length + 1) {
            wanted *= 2;
        }
        grown = realloc(*line, wanted);
        if (grown == NULL) {
            return 1;
        }
        *line = grown;
        *capacity = wanted;
    }
    memcpy(*line + *used, text, length + 1);
    *used += length;

    return 0;
}


/*
 * The line for sh which runs a script on a host, with an optional file to
 * read from, in a block from malloc (NULL if memory is short).  The script is
 * quoted for the shell on the other end, and that again for the local shell.
 * With the program of the questions (askpass) ssh may ask and uses the shared
 * connection of the host; without it ssh never asks (BatchMode).  The watch
 * never asks: it uses the connection which is up, and fails when there is
 * none.
 */
static char *
ssh_line(const struct net *net, const char *host, const char *script,
         const char *input, int watch)
{
    char *quoted_script = quote_alloc(script);
    char *remote = NULL;
    char *quoted_remote = NULL;
    char *quoted_input = NULL;
    char *quoted_control = NULL;
    char *quoted_config = NULL;
    char *line = NULL;
    const char *config = getenv("LMSB_SSH_CONFIG");
    size_t used = 0;
    size_t capacity = 0;
    size_t size;
    int bad = 0;

    if (quoted_script == NULL) {
        return NULL;
    }
    size = strlen(quoted_script) + 16;
    remote = malloc(size);
    if (remote == NULL) {
        free(quoted_script);

        return NULL;
    }
    snprintf(remote, size, "sh -c %s", quoted_script);
    quoted_remote = quote_alloc(remote);
    if (input != NULL) {
        quoted_input = quote_alloc(input);
    }
    if (net->askpass != NULL) {
        char control[PATH_MAX * 2];

        snprintf(control, sizeof control, "ControlPath=%s/m-%%C",
                 askpass_directory(net->askpass));
        quoted_control = quote_alloc(control);
    }
    if (config != NULL && config[0] != '\0') {
        quoted_config = quote_alloc(config);
    }
    if (quoted_remote == NULL || (input != NULL && quoted_input == NULL) ||
        (net->askpass != NULL && quoted_control == NULL) ||
        (config != NULL && config[0] != '\0' && quoted_config == NULL)) {
        bad = 1;
    }
    if (bad == 0 && net->askpass != NULL) {
        bad = line_add(&line, &used, &capacity,
                       "exec ssh -T -o ConnectTimeout=20") != 0 ||
            line_add(&line, &used, &capacity, watch != 0 ?
                     " -o ControlMaster=no -o BatchMode=yes" :
                     " -o ControlMaster=auto -o ControlPersist=10m") != 0 ||
            line_add(&line, &used, &capacity, " -o ") != 0 ||
            line_add(&line, &used, &capacity, quoted_control) != 0;
    } else if (bad == 0) {
        bad = line_add(&line, &used, &capacity,
                       "exec ssh -T -o BatchMode=yes -o ConnectTimeout=20");
    }
    if (bad == 0 && quoted_config != NULL) {
        bad = line_add(&line, &used, &capacity, " -F") != 0 ||
            line_add(&line, &used, &capacity, " ") != 0 ||
            line_add(&line, &used, &capacity, quoted_config) != 0;
    }
    if (bad == 0) {
        bad = line_add(&line, &used, &capacity, " -- ") != 0 ||
            line_add(&line, &used, &capacity, host) != 0 ||
            line_add(&line, &used, &capacity, " ") != 0 ||
            line_add(&line, &used, &capacity, quoted_remote) != 0;
    }
    if (bad == 0 && quoted_input != NULL) {
        bad = line_add(&line, &used, &capacity, " < ") != 0 ||
            line_add(&line, &used, &capacity, quoted_input) != 0;
    }
    if (bad != 0) {
        free(line);
        line = NULL;
    }
    free(quoted_script);
    free(remote);
    free(quoted_remote);
    free(quoted_input);
    free(quoted_control);
    free(quoted_config);

    return line;
}


static int
need_ssh(char *message, size_t size);


void
net_set_pump(struct net *net, net_pump_fn pump, void *context)
{
    net->pump = pump;
    net->pump_context = context;
}


int
remote_exec(struct net *net, const char *host, const char *script,
            char **output, size_t *length, int *status, char *message,
            size_t size)
{
    char *line;
    struct net_op *op;
    char note[NET_MESSAGE];
    struct net_host *known;
    int result = 0;
    int quiet;

    *output = NULL;
    *length = 0;
    *status = 0;
    message[0] = '\0';
    if (need_ssh(message, size) != 0) {
        return 1;
    }

    /* With the connection up the answer comes in a moment and no question
     * can arise: the loop of the editor is not run (a key typed meanwhile
     * waits for the end of the call).  Without it the loop runs, because a
     * question of ssh is answered in a dialog. */
    known = host_find(net, host, 0);
    quiet = known != NULL && known->state == HOST_UP;
    line = ssh_line(net, host, script, NULL, 0);
    if (line == NULL) {
        snprintf(message, size, "%s: out of memory.", host);

        return 1;
    }
    op = net_op_new(net, NET_REMOTE_EXEC, host);
    if (op == NULL) {
        free(line);
        snprintf(message, size, "%s: out of memory.", host);

        return 1;
    }
    snprintf(op->host, sizeof op->host, "%s", host);
    if (op_submit(op, line, note, sizeof note) != 0) {
        free(line);
        snprintf(message, size, "%s", note);

        return 1;
    }
    free(line);
    while (op->finished == 0) {
        if (net->pump != NULL && quiet == 0) {
            if (net->pump(net->pump_context) == 0) {
                op->detached = 1;
                snprintf(message, size, "%s: interrupted.", host);

                return 1;
            }
        } else {
            if (net->askpass != NULL) {
                askpass_poll(net->askpass);
            }
            jobs_poll(&net->jobs, POLL_MS);
            net_pump(net);
        }
    }
    if (op->failed != 0) {
        snprintf(message, size, "%s: %s", host, op->reason);
        result = 1;
    } else {
        *output = op->data;
        *length = op->length;
        *status = op->status;
        op->data = NULL;
        op->length = 0;
        if (*output == NULL) {
            *output = malloc(1);
            if (*output == NULL) {
                snprintf(message, size, "%s: out of memory.", host);
                result = 1;
            } else {
                (*output)[0] = '\0';
            }
        }
        if (result == 0 && op->status != 0) {
            last_line(op->error, op->error_length, message, size);
        }
    }
    op_release(op);

    return result;
}


const char *
remote_tilde_function(void)
{
    return tilde_fn;
}


int
remote_expand(struct net *net, const char *name, char *out, size_t size,
               char *message, size_t message_size)
{
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char script[SCRIPT_MAX];
    char *output = NULL;
    size_t length = 0;
    int status = 0;
    int n;

    message[0] = '\0';
    if (remote_is_name(name) == 0 ||
        remote_parse(name, host, sizeof host, path, sizeof path, message,
                     message_size) != 0 || path[0] != '~') {
        message[0] = '\0';
        if (strlen(name) >= size) {
            snprintf(message, message_size, "%s: the name is too long.",
                     name);

            return 1;
        }
        snprintf(out, size, "%s", name);

        return 0;
    }
    if (net == NULL) {
        snprintf(message, message_size, "There is no network for %s.", name);

        return 1;
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, message_size, "%s: the path is too long.", name);

        return 1;
    }
    snprintf(script, sizeof script, "%s"
             "lmsb_tilde %s || { echo \"${lmsb_e}\" >&2; exit 3; }\n"
             "printf '%%s' \"${lmsb_r}\"\n", tilde_fn, quoted);
    if (remote_exec(net, host, script, &output, &length, &status, message,
                    message_size) != 0) {
        return 1;
    }
    if (status != 0 || length == 0 || output[0] != '/') {
        char reason[NET_MESSAGE];

        snprintf(reason, sizeof reason, "%s: %.200s", name,
                 message[0] != '\0' ? message : "the home directory is not "
                 "known");
        snprintf(message, message_size, "%s", reason);
        free(output);

        return 1;
    }
    n = snprintf(out, size, "/ssh:%s:%s", host, output);
    free(output);
    if (n < 0 || conv_size(n) >= size) {
        snprintf(message, message_size, "%s: the name is too long.", name);

        return 1;
    }
    message[0] = '\0';

    return 0;
}


int
remote_command_line(struct net *net, const char *host, const char *directory,
                    const char *command, char **line, char *message,
                    size_t size)
{
    char quoted[PATH_MAX * 4 + 8];
    char *output = NULL;
    size_t length = 0;
    int status = 0;
    char *script;
    size_t room;

    *line = NULL;
    if (remote_exec(net, host, ":", &output, &length, &status, message,
                    size) != 0) {
        return 1;
    }
    free(output);
    if (net_quote(directory, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "The directory name is too long.");

        return 1;
    }
    room = strlen(tilde_fn) + strlen(quoted) + strlen(command) + 128;
    script = malloc(room);
    if (script == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    snprintf(script, room, "%slmsb_tilde %s || { echo \"${lmsb_e}\" >&2; "
             "exit 3; }\ncd \"${lmsb_r}\" && %s", tilde_fn, quoted, command);
    *line = ssh_line(net, host, script, NULL, 1);
    free(script);
    if (*line == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }

    return 0;
}


int
remote_terminal_line(struct net *net, const char *directory,
                     const char *command, char **line, char *message,
                     size_t size)
{
    static const char plain[] = "exec ssh -T ";
    char host[HOST_MAX];
    char path[PATH_MAX];
    char *made = NULL;
    char *terminal;
    size_t length;

    *line = NULL;
    if (remote_parse(directory, host, sizeof host, path, sizeof path,
                     message, size) != 0) {
        return 1;
    }
    if (remote_command_line(net, host, path,
                            command[0] != '\0' ? command :
                            "exec \"${SHELL:-/bin/sh}\"", &made, message,
                            size) != 0) {
        return 1;
    }
    if (strncmp(made, plain, strlen(plain)) != 0) {
        free(made);
        snprintf(message, size, "The line of ssh is not as expected.");

        return 1;
    }
    length = strlen(made) + 2;
    terminal = malloc(length);
    if (terminal == NULL) {
        free(made);
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    snprintf(terminal, length, "exec ssh -tt %s", made + strlen(plain));
    free(made);
    *line = terminal;

    return 0;
}


static int
need_ssh(char *message, size_t size)
{
    if (net_have_program("ssh") == 0) {
        snprintf(message, size, "The program ssh is not installed (package "
                 "openssh-client; see scripts/prereqs.list).");

        return 1;
    }

    return 0;
}


/* Take the pending request to keep the cursor (a read again after a change
 * on the other end) into a job. */
static void
op_take_view(struct net_op *op)
{
    struct net *net = op->net;

    if (net->restore != 0) {
        op->restore = 1;
        op->restore_line = net->restore_line;
        op->restore_column = net->restore_column;
        net->restore = 0;
    }
}


int
remote_open(struct net *net, const char *name, char *message, size_t size)
{
    char whole[REMOTE_PATH_MAX + HOST_MAX + 8];
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char script[SCRIPT_MAX];
    char functions[sizeof tilde_fn + sizeof settings_functions];
    char *line;
    struct net_op *op;
    int result;

    message[0] = '\0';
    net->restore = net->restore != 0 && remote_is_name(name) != 0;
    if (remote_expand(net, name, whole, sizeof whole, message, size) != 0) {
        net->restore = 0;

        return 1;
    }

    /* From here on the expanded name is the name of the file. */
    name = whole;
    if (remote_parse(name, host, sizeof host, path, sizeof path, message,
                     size) != 0 || need_ssh(message, size) != 0) {
        net->restore = 0;

        return 1;
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", name);
        net->restore = 0;

        return 1;
    }
    snprintf(functions, sizeof functions, "%s%s", tilde_fn,
             settings_functions);
    snprintf(script, sizeof script, read_script, functions, quoted);
    line = ssh_line(net, host, script, NULL, 0);
    if (line == NULL) {
        snprintf(message, size, "%s: out of memory.", name);
        net->restore = 0;

        return 1;
    }
    op = net_op_new(net, NET_REMOTE_OPEN, name);
    if (op == NULL) {
        free(line);
        snprintf(message, size, "%s: out of memory.", name);
        net->restore = 0;

        return 1;
    }
    snprintf(op->host, sizeof op->host, "%s", host);
    op_set_target(op, net->file);
    op_take_view(op);
    watch_invalidate(net, op->target);
    result = op_submit(op, line, message, size);
    free(line);

    return result;
}


/* ---- The back end of the file layer ---- */

static enum files_status
backend_open(void *context, struct file *file, const char *name,
             char *message, size_t size)
{
    struct net *net = context;
    char text[NET_MESSAGE];

    if (net->buffers != NULL ? net->buffers->owner(net->buffers->context,
                                                   file) == 0 :
        net->file != file) {
        snprintf(message, size, "%s: this file cannot be remote.", name);

        return FILES_ERROR;
    }
    if (remote_open(net, name, text, sizeof text) != 0) {
        snprintf(message, size, "%s", text);

        return FILES_ERROR;
    }
    snprintf(message, size, "Reading %s in the background.", name);

    return FILES_PENDING;
}


static enum files_status
backend_set_path(void *context, struct file *file, const char *name,
                 char *message, size_t size)
{
    char whole[REMOTE_PATH_MAX + HOST_MAX + 8];
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];

    if (remote_expand(context, name, whole, sizeof whole, message, size) !=
        0 || remote_parse(whole, host, sizeof host, path, sizeof path,
                          message, size) != 0) {
        return FILES_ERROR;
    }
    name = whole;
    if (adopt_file(file, context, name, 0, 0, 0) != 0) {
        snprintf(message, size, "%s: out of memory.", name);

        return FILES_ERROR;
    }

    return FILES_OK;
}


/* The line of a save, made when the save starts: the identity which the
 * script compares is the one the file has then, so that a save which waited
 * for the save before it compares with what that one wrote. */
static char *
save_line(struct net_op *op, char *message, size_t size)
{
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char expect[64];
    char recorded[64];
    char script[SCRIPT_MAX];
    char functions[sizeof tilde_fn + sizeof settings_functions];
    struct buffer *buffer;
    struct file *file;

    if (op_buffer(op, &buffer, &file) != 0) {
        snprintf(message, size, "The buffer of %s was closed before it was "
                 "written.", op->label);

        return NULL;
    }
    if (remote_parse(op->label, host, sizeof host, path, sizeof path, message,
                     size) != 0 ||
        net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is not good.", op->label);

        return NULL;
    }
    if (file->identity.exists != 0) {
        snprintf(expect, sizeof expect, "%ld %ld",
                 conv_long(file->identity.size),
                 conv_long(file->identity.modified.tv_sec));
    } else {
        snprintf(expect, sizeof expect, "none");
    }
    recorded[0] = '\0';
    if (file->identity.settings != 0) {
        snprintf(recorded, sizeof recorded, "%04o %lu %lu",
                 file->identity.mode, file->identity.owner,
                 file->identity.group);
    }
    snprintf(functions, sizeof functions, "%s%s", tilde_fn,
             settings_functions);
    snprintf(script, sizeof script, save_script, functions, quoted,
             op->force == 0 ? 1 : 0, expect,
             file->backup != 0 && file->saved_once == 0 ? 1 : 0, recorded,
             file->write_anyway != 0 ? 1 : 0, save_settings);

    return ssh_line(op->net, host, script, op->data_file, 0);
}


static enum files_status
backend_save(void *context, struct file *file, int force, char *message,
             size_t size)
{
    struct net *net = context;
    char host[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    struct net_op *op;
    int fd;

    if (remote_parse(file->path, host, sizeof host, path, sizeof path,
                     message, size) != 0 || need_ssh(message, size) != 0) {
        return FILES_ERROR;
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", file->path);

        return FILES_ERROR;
    }
    if (file->write_anyway == 0 && file->identity.exists != 0 &&
        file->identity.settings != 0 && file->identity.writable == 0) {
        snprintf(message, size, "%s: the file is read only on the disk",
                 file->path);

        return FILES_READ_ONLY;
    }
    op = net_op_new(net, NET_REMOTE_SAVE, file->path);
    if (op == NULL) {
        snprintf(message, size, "%s: out of memory.", file->path);

        return FILES_ERROR;
    }
    op->file = file;
    op->force = force;
    op->make_line = save_line;
    snprintf(op->host, sizeof op->host, "%s", host);
    op_set_target(op, file);
    fd = make_temp(op->data_file, sizeof op->data_file);
    if (fd < 0 || buffer_save_fd(file->buffer, fd) != 0 || close(fd) != 0) {
        if (fd >= 0) {
            close(fd);
        }
        net_op_drop(op);
        snprintf(message, size, "%s: cannot make the temporary file.",
                 file->path);

        return FILES_ERROR;
    }
    watch_invalidate(net, op->target);
    if (op_submit(op, NULL, message, size) != 0) {
        return FILES_ERROR;
    }
    snprintf(message, size, "Writing %s in the background.", file->path);

    return FILES_PENDING;
}


/* The buffer number of a file, or zero. */
static int
file_target(const struct net *net, const struct file *file)
{
    if (net->buffers != NULL) {
        return net->buffers->owner(net->buffers->context, file);
    }

    return 0;
}


static enum files_status
backend_check(void *context, const struct file *file, char *message,
              size_t size)
{
    struct net *net = context;
    struct net_watch *slot = watch_slot(net, file_target(net, file), 0);

    if (slot != NULL && slot->have != 0 && slot->missing == 0 &&
        file->identity.exists != 0 &&
        (slot->answer.size != file->identity.size ||
         slot->answer.modified.tv_sec != file->identity.modified.tv_sec)) {
        snprintf(message, size, "%s: the file was changed on the other "
                 "computer after it was read.", file->path);

        return FILES_CHANGED;
    }

    return FILES_OK;
}


/* Ask for the identity of an open remote file, as the check of a local file
 * stats it.  The answer of the job which was started before is given first;
 * a new job is started only when "start" is not zero and none is running. */
static int
backend_identity(void *context, struct file *file, int id, int start,
                 struct file_identity *now)
{
    struct net *net = context;
    struct net_watch *slot = watch_slot(net, id, 1);
    struct net_op *other;
    struct net_host *host;
    char hostname[HOST_MAX];
    char path[REMOTE_PATH_MAX];
    char quoted[REMOTE_PATH_MAX * 4 + 8];
    char script[SCRIPT_MAX];
    char text[NET_MESSAGE];
    char *line;
    struct net_op *op;

    if (slot == NULL) {
        return REMOTE_WATCH_SKIP;
    }
    if (slot->fresh != 0) {
        slot->fresh = 0;
        if (slot->missing != 0) {
            return REMOTE_WATCH_SKIP;
        }
        *now = slot->answer;

        return REMOTE_WATCH_READY;
    }
    if (slot->running != 0) {
        return REMOTE_WATCH_PENDING;
    }
    if (start == 0 || file->path == NULL || net_have_program("ssh") == 0 ||
        remote_parse(file->path, hostname, sizeof hostname, path,
                     sizeof path, text, sizeof text) != 0) {
        return REMOTE_WATCH_SKIP;
    }
    host = host_find(net, hostname, 0);
    if (host == NULL || host->state != HOST_UP) {
        return REMOTE_WATCH_SKIP;
    }
    for (other = net->ops; other != NULL; other = other->next) {
        if (other->target == id && other->kind != NET_REMOTE_WATCH) {
            return REMOTE_WATCH_PENDING;
        }
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        return REMOTE_WATCH_SKIP;
    }
    snprintf(script, sizeof script, stat_script, tilde_fn, quoted);
    line = ssh_line(net, hostname, script, NULL, 1);
    if (line == NULL) {
        return REMOTE_WATCH_SKIP;
    }
    op = net_op_new(net, NET_REMOTE_WATCH, file->path);
    if (op == NULL) {
        free(line);

        return REMOTE_WATCH_SKIP;
    }
    snprintf(op->host, sizeof op->host, "%s", hostname);
    op->target = id;
    op->epoch = slot->epoch;
    slot->running = 1;
    if (op_submit(op, line, text, sizeof text) != 0) {
        slot->running = 0;
        free(line);

        return REMOTE_WATCH_SKIP;
    }
    free(line);

    return REMOTE_WATCH_PENDING;
}


static const struct file_backend backend = {
    backend_open,
    backend_set_path,
    backend_save,
    backend_check,
    backend_identity
};


const struct file_backend *
remote_backend(void)
{
    return &backend;
}
