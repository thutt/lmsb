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
 * Unit test of the questions of ssh (src/askpass.c) and of the program
 * lmsb-askpass (src/askpass_main.c): the private directory and its mode, a
 * secret, a host key question, a cancel, an answer which comes later while
 * the editor goes on, a long question with line feeds, the end of the
 * directory.  The program is the real one (the Makefile gives its place in
 * LMSB_ASKPASS_HELPER); the answers are given by a hook of the test.
 */

#define _POSIX_C_SOURCE 200809L

#include "askpass.h"
#include "check.h"
#include "conv.h"
#include "test_tmp.h"

#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

struct seen {
    int count;
    int id;
    enum askpass_kind kind;
    char tag[ASKPASS_TAG];
    char prompt[ASKPASS_TEXT];
    const char *answer;     /* NULL cancels. */
    int later;              /* Keep the question; the test answers. */
};

static struct askpass ap;
static struct seen seen;
static char base[PATH_MAX];


static void
on_ask(void *context, const struct askpass_question *question)
{
    struct seen *s = context;

    s->count++;
    s->id = question->id;
    s->kind = question->kind;
    snprintf(s->tag, sizeof s->tag, "%s", question->tag);
    snprintf(s->prompt, sizeof s->prompt, "%s", question->prompt);
    if (s->later == 0) {
        askpass_answer(&ap, question->id, s->answer);
    }
}


/* Run the program; the editor side is served while it runs.  "tests" is a
 * function called at every turn while the child runs. */
static int
run_helper(const char *prompt, const char *mode, const char *tag,
           int use_socket, char *output, size_t size, void (*step)(int))
{
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    int fds[2];
    pid_t pid;
    int status = 0;
    int turns = 0;
    size_t used = 0;

    output[0] = '\0';
    if (helper == NULL || pipe(fds) != 0) {
        printf("FAILED: LMSB_ASKPASS_HELPER or pipe\n");
        failures++;

        return -1;
    }
    pid = fork();
    if (pid == 0) {
        dup2(fds[1], 1);
        close(fds[0]);
        close(fds[1]);
        if (use_socket != 0) {
            setenv("LMSB_ASKPASS_SOCKET", askpass_socket(&ap), 1);
        } else {
            unsetenv("LMSB_ASKPASS_SOCKET");
        }
        setenv("LMSB_ASKPASS_TAG", tag, 1);
        if (mode != NULL) {
            setenv("SSH_ASKPASS_PROMPT", mode, 1);
        } else {
            unsetenv("SSH_ASKPASS_PROMPT");
        }
        {
            char program[PATH_MAX];
            char *argv[3];
            char *text = malloc(strlen(prompt) + 1);

            snprintf(program, sizeof program, "%s", helper);
            if (text == NULL) {
                _exit(126);
            }
            strcpy(text, prompt);
            argv[0] = program;
            argv[1] = text;
            argv[2] = NULL;
            execv(program, argv);
        }
        _exit(127);
    }
    close(fds[1]);
    while (waitpid(pid, &status, WNOHANG) == 0 && turns < 5000) {
        struct timespec nap = { 0, 2000000 };

        askpass_poll(&ap);
        if (step != NULL) {
            step(turns);
        }
        nanosleep(&nap, NULL);
        turns++;
    }
    while (used + 1 < size) {
        ssize_t n = read(fds[0], output + used, size - 1 - used);

        if (n <= 0) {
            break;
        }
        used += conv_size(n);
    }
    output[used] = '\0';
    close(fds[0]);
    if (turns >= 5000) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        printf("FAILED: the program did not end\n");
        failures++;
    }

    return WIFEXITED(status) != 0 ? WEXITSTATUS(status) : -1;
}


static void
answer_at_ten(int turn)
{
    if (turn == 10) {
        CHECK(seen.count == 1);
        askpass_answer(&ap, seen.id, "late answer");
    }
}


static void
test_directory(void)
{
    struct stat info;
    char socket_path[PATH_MAX];

    CHECK(askpass_directory(&ap)[0] == '/');
    CHECK(stat(askpass_directory(&ap), &info) == 0);
    CHECK(S_ISDIR(info.st_mode) != 0);
    CHECK((info.st_mode & 0777) == 0700);
    snprintf(socket_path, sizeof socket_path, "%s/a", askpass_directory(&ap));
    CHECK_TEXT(askpass_socket(&ap), socket_path);
    CHECK(stat(askpass_socket(&ap), &info) == 0);
    CHECK(S_ISSOCK(info.st_mode) != 0);
    CHECK(strlen(askpass_socket(&ap)) < 107 - 17 - 43);
}


static void
test_questions(void)
{
    char out[ASKPASS_TEXT + 64];
    char big[3000];
    size_t i;

    /* A secret: the answer is printed with a line feed. */
    memset(&seen, 0, sizeof seen);
    seen.answer = "s3cret pass";
    CHECK(run_helper("Enter passphrase for key '/x/y':  ", "", "job-1", 1, out,
                     sizeof out, NULL) == 0);
    CHECK_TEXT(out, "s3cret pass\n");
    CHECK(seen.count == 1);
    CHECK(seen.kind == ASKPASS_SECRET);
    CHECK_TEXT(seen.tag, "job-1");
    CHECK_TEXT(seen.prompt, "Enter passphrase for key '/x/y':  ");
    CHECK(askpass_was_cancelled(&ap, "job-1") == 0);

    /* A host key question by its text (older versions of ssh). */
    memset(&seen, 0, sizeof seen);
    seen.answer = "yes";
    CHECK(run_helper("Are you sure you want to continue connecting "
                     "(yes/no/[fingerprint])? ", NULL, "job-2", 1, out,
                     sizeof out, NULL) == 0);
    CHECK_TEXT(out, "yes\n");
    CHECK(seen.kind == ASKPASS_YESNO);

    /* The same, by SSH_ASKPASS_PROMPT=confirm: "no" is a refusal. */
    memset(&seen, 0, sizeof seen);
    seen.answer = "no";
    CHECK(run_helper("Do you want to?", "confirm", "job-3", 1, out,
                     sizeof out, NULL) == 1);
    CHECK(seen.kind == ASKPASS_YESNO);
    CHECK(askpass_was_cancelled(&ap, "job-3") != 0);
    CHECK(askpass_was_cancelled(&ap, "job-2") == 0);

    /* An information. */
    memset(&seen, 0, sizeof seen);
    seen.answer = "";
    CHECK(run_helper("Touch your key.", "none", "job-4", 1, out, sizeof out,
                     NULL) == 0);
    CHECK(seen.kind == ASKPASS_INFO);

    /* A cancel: no output, status one, and the job is known as cancelled. */
    memset(&seen, 0, sizeof seen);
    seen.answer = NULL;
    CHECK(run_helper("user@host's password: ", "", "job-5", 1, out,
                     sizeof out, NULL) == 1);
    CHECK_TEXT(out, "");
    CHECK(askpass_was_cancelled(&ap, "job-5") != 0);

    /* The answer comes later: the editor goes on meanwhile. */
    memset(&seen, 0, sizeof seen);
    seen.later = 1;
    CHECK(run_helper("password: ", "", "job-6", 1, out, sizeof out,
                     answer_at_ten) == 0);
    CHECK_TEXT(out, "late answer\n");

    /* A long question with line feeds arrives whole. */
    for (i = 0; i + 1 < sizeof big; i++) {
        big[i] = i % 70 == 69 ? '\n' : conv_char('a' + conv_i64(i % 26));
    }
    big[sizeof big - 1] = '\0';
    memset(&seen, 0, sizeof seen);
    seen.answer = "ok";
    CHECK(run_helper(big, "", "job-7", 1, out, sizeof out, NULL) == 0);
    CHECK_TEXT(seen.prompt, big);

    /* No socket in the environment: status two, nothing is asked. */
    memset(&seen, 0, sizeof seen);
    CHECK(run_helper("x", "", "job-8", 0, out, sizeof out, NULL) == 2);
    CHECK(seen.count == 0);
}


int
main(void)
{
    char message[300];
    const char *tmpdir = getenv("TMPDIR");
    char directory[PATH_MAX];
    char path[PATH_MAX + 16];
    FILE *stream;

    signal(SIGPIPE, SIG_IGN);
    snprintf(base, sizeof base, "%s",
             tmpdir != NULL && strlen(tmpdir) <= 32 && tmpdir[0] == '/' ?
             tmpdir : "/tmp");
    CHECK(askpass_start(&ap, base, on_ask, &seen, message,
                        sizeof message) == 0);
    test_directory();
    test_questions();

    /* The end removes the directory with what a shared connection left. */
    snprintf(directory, sizeof directory, "%s", askpass_directory(&ap));
    snprintf(path, sizeof path, "%s/m-0123", directory);
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fclose(stream);
    }
    askpass_stop(&ap);
    CHECK(access(directory, F_OK) != 0);
    CHECK(askpass_directory(&ap)[0] == '\0');

    /* A place which is too long for the name of a socket is refused. */
    CHECK(askpass_start(&ap, "/tmp/0123456789012345678901234567890123456789"
                        "0123456789", on_ask, &seen, message,
                        sizeof message) != 0);
    CHECK(strstr(message, "private directory") != NULL);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_askpass: all checks passed\n");

    return 0;
}
