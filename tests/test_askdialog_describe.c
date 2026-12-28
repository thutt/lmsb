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
 * Unit test of the description of the dialog of a question by the macro
 * command askdialog::describe (macros/askdialog.cb), which the C code reaches
 * through macro_describe_question.  Each sample is a kind of question, whether
 * it is a question of a macro, a prompt, and the text which dialog_parse reads.
 * The texts were written by the C code which made the descriptions before the
 * macro took them over (C218b, D208); the macro must give the same text for
 * every sample.  The test needs no display.
 */

#define _POSIX_C_SOURCE 200809L

#include "askdialog.h"
#include "check.h"
#include "macro.h"
#include "macro_dialog.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sample {
    enum askpass_kind kind;
    int from_macro;
    const char *prompt;
    const char *text;
};

/* The samples and the texts which the C code gave for them. */
static const struct sample samples[] = {
    {
        ASKPASS_SECRET,
        0,
        "",
        "dialog 68 6 \"Password\"\n"
        "text 1 0 \"A question.\"\n"
        "edit answer 1 2 66 password \"\"\n"
        "button ok 22 4 \"OK\" default\n"
        "button cancel 36 4 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        0,
        "\012",
        "dialog 68 4 \"Question of ssh\"\n"
        "text 1 0 \"\"\n"
        "button yes 24 2 \"&Yes\" default\n"
        "button no 36 2 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        0,
        "abc",
        "dialog 68 4 \"Message of ssh\"\n"
        "text 1 0 \"abc\"\n"
        "button ok 30 2 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        1,
        "abc\012",
        "dialog 68 6 \"Password\"\n"
        "text 1 0 \"abc\"\n"
        "edit answer 1 2 66 password \"\"\n"
        "button ok 22 4 \"OK\" default\n"
        "button cancel 36 4 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        1,
        "abc\012\012",
        "dialog 68 5 \"Question\"\n"
        "text 1 0 \"abc\"\n"
        "text 1 1 \"\"\n"
        "button yes 24 3 \"&Yes\" default\n"
        "button no 36 3 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        1,
        "\012\012x",
        "dialog 68 6 \"Message\"\n"
        "text 1 0 \"\"\n"
        "text 1 1 \"\"\n"
        "text 1 2 \"x\"\n"
        "button ok 30 4 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        0,
        "line1\012line2\012line3",
        "dialog 68 8 \"Password\"\n"
        "text 1 0 \"line1\"\n"
        "text 1 1 \"line2\"\n"
        "text 1 2 \"line3\"\n"
        "edit answer 1 4 66 password \"\"\n"
        "button ok 22 6 \"OK\" default\n"
        "button cancel 36 6 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        0,
        "012345678901234567890123456789012345678901234567890123456789"
        "0123",
        "dialog 68 4 \"Question of ssh\"\n"
        "text 1 0 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "button yes 24 2 \"&Yes\" default\n"
        "button no 36 2 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        0,
        "012345678901234567890123456789012345678901234567890123456789"
        "01234",
        "dialog 68 5 \"Message of ssh\"\n"
        "text 1 0 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "text 1 1 \"4\"\n"
        "button ok 30 3 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        1,
        "012345678901234567890123456789012345678901234567890123456789"
        "0123456789",
        "dialog 68 7 \"Password\"\n"
        "text 1 0 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "text 1 1 \"456789\"\n"
        "edit answer 1 3 66 password \"\"\n"
        "button ok 22 5 \"OK\" default\n"
        "button cancel 36 5 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        1,
        "Enter passphrase for key '/home/u/.ssh/id_rsa': ",
        "dialog 68 4 \"Question\"\n"
        "text 1 0 \"Enter passphrase for key '/home/u/.ssh/id_rsa': "
        "\"\n"
        "button yes 24 2 \"&Yes\" default\n"
        "button no 36 2 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        1,
        "say \"hi\" and back\\slash",
        "dialog 68 4 \"Message\"\n"
        "text 1 0 \"say 'hi' and back/slash\"\n"
        "button ok 30 2 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        0,
        "tab\011here\001 ctl\177 del",
        "dialog 68 6 \"Password\"\n"
        "text 1 0 \"tab?here? ctl? del\"\n"
        "edit answer 1 2 66 password \"\"\n"
        "button ok 22 4 \"OK\" default\n"
        "button cancel 36 4 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        0,
        "caf\303\251 au lait",
        "dialog 68 4 \"Question of ssh\"\n"
        "text 1 0 \"caf?? au lait\"\n"
        "button yes 24 2 \"&Yes\" default\n"
        "button no 36 2 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        0,
        "The authenticity of host 'h (1.2.3.4)' can't be established."
        "\012ECDSA key fingerprint is SHA256:abc.\012Are you sure you"
        " want to continue connecting (yes/no)? ",
        "dialog 68 6 \"Message of ssh\"\n"
        "text 1 0 \"The authenticity of host 'h (1.2.3.4)' can't be e"
        "stablished.\"\n"
        "text 1 1 \"ECDSA key fingerprint is SHA256:abc.\"\n"
        "text 1 2 \"Are you sure you want to continue connecting (yes"
        "/no)? \"\n"
        "button ok 30 4 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        1,
        "a\012\012\012\012b\012\012\012\012\012\012\012\012\012\012c"
        "\012d\012e",
        "dialog 68 15 \"Password\"\n"
        "text 1 0 \"a\"\n"
        "text 1 1 \"\"\n"
        "text 1 2 \"\"\n"
        "text 1 3 \"\"\n"
        "text 1 4 \"b\"\n"
        "text 1 5 \"\"\n"
        "text 1 6 \"\"\n"
        "text 1 7 \"\"\n"
        "text 1 8 \"\"\n"
        "text 1 9 \"\"\n"
        "edit answer 1 11 66 password \"\"\n"
        "button ok 22 13 \"OK\" default\n"
        "button cancel 36 13 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        1,
        "x\012\012",
        "dialog 68 5 \"Question\"\n"
        "text 1 0 \"x\"\n"
        "text 1 1 \"\"\n"
        "button yes 24 3 \"&Yes\" default\n"
        "button no 36 3 \"&No\" cancel\n"
    },
    {
        ASKPASS_INFO,
        1,
        "one\012two\012three\012four\012five\012six\012seven\012eight"
        "\012nine\012ten\012eleven\012",
        "dialog 68 13 \"Message\"\n"
        "text 1 0 \"one\"\n"
        "text 1 1 \"two\"\n"
        "text 1 2 \"three\"\n"
        "text 1 3 \"four\"\n"
        "text 1 4 \"five\"\n"
        "text 1 5 \"six\"\n"
        "text 1 6 \"seven\"\n"
        "text 1 7 \"eight\"\n"
        "text 1 8 \"nine\"\n"
        "text 1 9 \"ten\"\n"
        "button ok 30 11 \"OK\" default cancel\n"
    },
    {
        ASKPASS_SECRET,
        0,
        "012345678901234567890123456789012345678901234567890123456789"
        "0123\0120123456789012345678901234567890123456789012345678901"
        "234567890123\01201234567890123456789012345678901234567890123"
        "45678901234567890123\012tail",
        "dialog 68 9 \"Password\"\n"
        "text 1 0 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "text 1 1 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "text 1 2 \"0123456789012345678901234567890123456789012345678"
        "901234567890123\"\n"
        "text 1 3 \"tail\"\n"
        "edit answer 1 5 66 password \"\"\n"
        "button ok 22 7 \"OK\" default\n"
        "button cancel 36 7 \"Cancel\" cancel\n"
    },
    {
        ASKPASS_YESNO,
        0,
        "~!@#$%^&*()_+{}|:<>?`-=[];',./ ~ end",
        "dialog 68 4 \"Question of ssh\"\n"
        "text 1 0 \"~!@#$%^&*()_+{}|:<>?`-=[];',./ ~ end\"\n"
        "button yes 24 2 \"&Yes\" default\n"
        "button no 36 2 \"&No\" cancel\n"
    },
};


static struct macro_engine *engine;


/* Prints the messages of the macros, which tell why a description fails. */
static void
sink(void *context, int is_error, const char *text)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(is_error);
    printf("macro: %s\n", text);
}


/* The macro files come from the source tree. */
static int
load(void *context, const char *name, int system, char **text, size_t *length)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    char *block;
    size_t got;

    LMSB_UNUSED(context);
    LMSB_UNUSED(system);
    snprintf(path, sizeof path, "%s/%s", LMSB_MACROS_SOURCE, name);
    stream = fopen(path, "rb");
    if (stream == NULL) {
        return 1;
    }
    block = malloc(65536);
    if (block == NULL) {
        fclose(stream);

        return 1;
    }
    got = fread(block, 1, 65535, stream);
    fclose(stream);
    block[got] = '\0';
    *text = block;
    *length = got;

    return 0;
}


int
main(void)
{
    char text[ASKPASS_TEXT * 2];
    char small[8];
    size_t i;

    engine = macro_engine_new();
    CHECK(engine != NULL);
    CHECK(macro_lib_register(engine) == 0);
    CHECK(macro_dialog_register(engine) == 0);
    macro_set_loader(engine, load, NULL);
    macro_set_message_sink(engine, sink, NULL);
    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        const struct sample *s = &samples[i];

        CHECK(macro_describe_question(s->kind, s->from_macro, s->prompt,
                                      text, sizeof text) == 0);
        CHECK_TEXT(text, s->text);
    }

    /* A text which does not fit in the buffer is an error. */
    CHECK(macro_describe_question(ASKPASS_INFO, 0, "abc", small,
                                  sizeof small) != 0);
    macro_engine_free(engine);
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_askdialog_describe: all checks passed\n");

    return 0;
}
