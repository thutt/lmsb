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
 * Unit test of the dialog of the questions of ssh (src/askdialog.c) with the
 * real program lmsb-askpass: a password is typed and never drawn (stars are),
 * Esc is a cancel, a host key question of several lines has the buttons Yes
 * and No, Enter says yes and the No button says no and counts as a cancel.
 * The dialog is on a stack of layers, and the test drives the loop which the
 * main loop of the editor drives (askpass_poll, askdialog_step); it needs no
 * display.
 */

#define _POSIX_C_SOURCE 200809L

#include "askdialog.h"
#include "check.h"
#include "conv.h"
#include "keynames.h"
#include "layer.h"
#include "screen.h"
#include "test_tmp.h"

#include <signal.h>
#include <sys/wait.h>
#include <time.h>

#define COLUMNS 80
#define ROWS 24

static struct askpass ap;
static struct askdialog ad;
static struct layer_stack stack;
static struct screen *screen;
static char drawn[COLUMNS * ROWS * 4 + ROWS + 1];


/* What the dialog draws now, row by row. */
static void
draw_text(void)
{
    size_t used = 0;
    int row;
    int column;

    screen_fill(screen, 0, 0, COLUMNS, ROWS, ' ', ROLE_TEXT);
    layer_stack_compose(&stack, screen);
    for (row = 0; row < ROWS; row++) {
        for (column = 0; column < COLUMNS; column++) {
            const struct cell *cell = screen_cell(screen, column, row);
            uint32_t ch = cell->ch;

            drawn[used] = ch >= 0x20 && ch < 0x7f ? conv_char(ch) : ' ';
            used++;
        }
        drawn[used] = '\n';
        used++;
    }
    drawn[used] = '\0';
}


static void
send_key(const char *name, const char *text)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    layer_stack_event(&stack, &event);
}


struct script {
    const char *keys;       /* Characters to type (names for the others). */
    const char *finish;     /* The key which ends the dialog. */
    int seen_dialog;
    char before[sizeof drawn];
};


/* Run the program with the question; once the dialog is open the script
 * types and finishes it.  Returns the exit status of the program. */
static int
run(const char *prompt, const char *mode, const char *tag,
    struct script *script, char *output, size_t size)
{
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    int fds[2];
    pid_t pid;
    int status = 0;
    int turns = 0;
    size_t used = 0;

    output[0] = '\0';
    CHECK(helper != NULL && pipe(fds) == 0);
    pid = fork();
    if (pid == 0) {
        char program[PATH_MAX];
        char *argv[3];
        char *text = malloc(strlen(prompt) + 1);

        dup2(fds[1], 1);
        close(fds[0]);
        close(fds[1]);
        setenv("LMSB_ASKPASS_SOCKET", askpass_socket(&ap), 1);
        setenv("LMSB_ASKPASS_TAG", tag, 1);
        setenv("SSH_ASKPASS_PROMPT", mode, 1);
        snprintf(program, sizeof program, "%s", helper);
        if (text == NULL) {
            _exit(126);
        }
        strcpy(text, prompt);
        argv[0] = program;
        argv[1] = text;
        argv[2] = NULL;
        execv(program, argv);
        _exit(127);
    }
    close(fds[1]);
    while (waitpid(pid, &status, WNOHANG) == 0 && turns < 5000) {
        struct timespec nap = { 0, 2000000 };

        askpass_poll(&ap);
        askdialog_step(&ad, COLUMNS, ROWS);
        if (script->seen_dialog == 0 && stack.count > 0) {
            const char *at;

            script->seen_dialog = 1;
            for (at = script->keys; *at != '\0'; at++) {
                char text[2] = { *at, '\0' };

                send_key(text, text);
            }
            draw_text();
            memcpy(script->before, drawn, sizeof drawn);
            send_key(script->finish, "");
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
    CHECK(turns < 5000);
    if (turns >= 5000) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }

    return WIFEXITED(status) != 0 ? WEXITSTATUS(status) : -1;
}


int
main(void)
{
    char message[300];
    char out[256];
    const char *tmpdir = getenv("TMPDIR");
    char base[PATH_MAX];
    struct script script;

    signal(SIGPIPE, SIG_IGN);
    snprintf(base, sizeof base, "%s",
             tmpdir != NULL && strlen(tmpdir) <= 32 && tmpdir[0] == '/' ?
             tmpdir : "/tmp");
    screen = screen_new(COLUMNS, ROWS);
    CHECK(screen != NULL);
    layer_stack_init(&stack);
    askdialog_init(&ad, &ap, &stack);
    CHECK(askpass_start(&ap, base, askdialog_ask, &ad, message,
                        sizeof message) == 0);

    /* A password: typed, drawn as stars, given back with Enter. */
    memset(&script, 0, sizeof script);
    script.keys = "hunter2";
    script.finish = "Enter";
    CHECK(run("user@host's password: ", "", "j1", &script, out,
              sizeof out) == 0);
    CHECK_TEXT(out, "hunter2\n");
    CHECK(script.seen_dialog != 0);
    CHECK(strstr(script.before, "password:") != NULL);
    CHECK(strstr(script.before, "hunter2") == NULL);
    CHECK(strstr(script.before, "*******") != NULL);
    CHECK(stack.count == 0);
    CHECK(ad.active == 0);

    /* Esc cancels. */
    memset(&script, 0, sizeof script);
    script.keys = "abc";
    script.finish = "Esc";
    CHECK(run("Enter passphrase for key 'k': ", "", "j2", &script, out,
              sizeof out) == 1);
    CHECK_TEXT(out, "");
    CHECK(askpass_was_cancelled(&ap, "j2") != 0);
    CHECK(stack.count == 0);

    /* A host key question of several lines: Enter says yes. */
    memset(&script, 0, sizeof script);
    script.keys = "";
    script.finish = "Enter";
    CHECK(run("The authenticity of host 'h (1.2.3.4)' can't be "
              "established.\nED25519 key fingerprint is SHA256:abcdefghij.\n"
              "Are you sure you want to continue connecting "
              "(yes/no/[fingerprint])? ", "", "j3", &script, out,
              sizeof out) == 0);
    CHECK_TEXT(out, "yes\n");
    CHECK(strstr(script.before, "authenticity of host") != NULL);
    CHECK(strstr(script.before, "fingerprint is SHA256") != NULL);
    CHECK(strstr(script.before, "Yes") != NULL);
    CHECK(strstr(script.before, "No") != NULL);
    CHECK(askpass_was_cancelled(&ap, "j3") == 0);

    /* Esc on that question is the No button: a refusal. */
    memset(&script, 0, sizeof script);
    script.keys = "";
    script.finish = "Esc";
    CHECK(run("Continue connecting (yes/no)? ", "confirm", "j4", &script, out,
              sizeof out) == 1);
    CHECK(askpass_was_cancelled(&ap, "j4") != 0);
    CHECK(stack.count == 0);

    /* The end: nothing is left. */
    askdialog_free(&ad);
    askpass_stop(&ap);
    screen_free(screen);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_askdialog: all checks passed\n");

    return 0;
}
