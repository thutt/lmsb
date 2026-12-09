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
 * Unit test of the cache of directories which macros give to the editor
 * (src/dircache.c): a listing is kept and found, the facts about a name
 * come from the directory of the name or from the directory itself, a name
 * which is not there and a directory which was never given are told apart,
 * a listing which says that the directory cannot be read keeps the reason,
 * a directory is forgotten, the oldest of too many is dropped, and the
 * completion of a name asks for a directory which is missing.  No display
 * and no network are needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "dircache.h"
#include "prompt_services.h"
#include "unused.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static char wanted[256];
static int wanted_count;

static const char listing[] =
    "d\t755\tuser\t4096\t1700000000.5\t\td\t.\n"
    "d\t755\troot\t4096\t1600000000.0\t\td\t..\n"
    "f\t644\tuser\t6\t1700000001.0\t\tf\talpha.txt\n"
    "d\t750\tuser\t4096\t1700000002.0\t\td\tsub\n"
    "l\t777\tuser\t9\t1700000003.0\talpha.txt\tf\tlink\n"
    "l\t777\tuser\t7\t1700000004.0\tnowhere\tN\tdangling\n"
    "l\t777\tuser\t3\t1700000005.0\tsub\td\tdirlink\n"
    "f\t600\tuser\t1\t1700000006.0\t\tf\t.hidden\n";


static void
want(void *context, const char *directory)
{
    LMSB_UNUSED(context);
    snprintf(wanted, sizeof wanted, "%s", directory);
    wanted_count++;
}


static void
complete(const char *text, int dirs_only, char *out, size_t size)
{
    struct completion found;
    size_t i;

    out[0] = '\0';
    CHECK(service_path(text, dirs_only, 0, &found) == 0);
    for (i = 0; i < found.count; i++) {
        size_t used = strlen(out);

        snprintf(out + used, size - used, "%s%s", i > 0 ? "|" : "",
                 found.items[i]);
    }
    completion_free(&found);
}


static void
test_put_and_stat(void)
{
    char message[256];
    struct dircache_entry entry;
    const struct dircache_dir *dir;

    CHECK(dircache_get("/ssh:h:/d") == NULL);
    CHECK(dircache_put("/ssh:h:/d/", listing, message, sizeof message) == 0);
    dir = dircache_get("/ssh:h:/d");
    CHECK(dir != NULL && dir->count == 8);
    CHECK(dircache_get("/ssh:h:/d/") == dir);

    /* A name of the directory, a link, a link which leads nowhere. */
    CHECK(dircache_stat("/ssh:h:/d/alpha.txt", &entry, message,
                        sizeof message) == 0);
    CHECK(entry.type == '-' && entry.size == 6);
    CHECK(S_ISREG(entry.mode) != 0 && (entry.mode & 0777) == 0644);
    CHECK(strcmp(entry.owner, "user") == 0 && entry.modified == 1700000001);
    CHECK(dircache_stat("/ssh:h:/d/link", &entry, message,
                        sizeof message) == 0);
    CHECK(entry.type == 'l' && entry.followed == '-');
    CHECK(strcmp(entry.target, "alpha.txt") == 0);
    CHECK(dircache_stat("/ssh:h:/d/dangling", &entry, message,
                        sizeof message) == 0);
    CHECK(entry.followed == '?');
    CHECK(dircache_stat("/ssh:h:/d/dirlink", &entry, message,
                        sizeof message) == 0);
    CHECK(entry.followed == 'd');

    /* The directory itself, by its own entry. */
    CHECK(dircache_stat("/ssh:h:/d", &entry, message, sizeof message) == 0);
    CHECK(entry.type == 'd' && strcmp(entry.name, "d") == 0);

    /* A name which is not in a known directory, a name in a directory which
     * was not given. */
    CHECK(dircache_stat("/ssh:h:/d/nothing", &entry, message,
                        sizeof message) == 2);
    CHECK(strcmp(message, "No such file or directory") == 0);
    CHECK(dircache_stat("/ssh:h:/other/x", &entry, message,
                        sizeof message) == 1);
    CHECK(entry.type == '-' && entry.known == 0);
}


static void
test_errors_and_forget(void)
{
    char message[256];
    struct dircache_entry entry;
    const struct dircache_dir *dir;

    CHECK(dircache_put("/ssh:h:/bad", "!Not a directory\n", message,
                       sizeof message) == 0);
    dir = dircache_get("/ssh:h:/bad");
    CHECK(dir != NULL && strcmp(dir->error, "Not a directory") == 0);
    CHECK(dircache_stat("/ssh:h:/bad", &entry, message, sizeof message) ==
          2);
    CHECK(strcmp(message, "Not a directory") == 0);

    /* A change of a name makes the directory of the name stale. */
    dircache_forget_parent("/ssh:h:/d/alpha.txt");
    CHECK(dircache_get("/ssh:h:/d") == NULL);
    CHECK(dircache_put("/ssh:h:/d", listing, message, sizeof message) == 0);
    dircache_forget("/ssh:h:/d");
    CHECK(dircache_get("/ssh:h:/d") == NULL);
    CHECK(dircache_put("/ssh:h:/d", listing, message, sizeof message) == 0);
    dircache_forget_all();
    CHECK(dircache_get("/ssh:h:/d") == NULL);
    CHECK(dircache_get("/ssh:h:/bad") == NULL);
}


static void
test_oldest_is_dropped(void)
{
    char message[256];
    char path[64];
    int i;

    dircache_forget_all();
    for (i = 0; i < DIRCACHE_DIRS + 2; i++) {
        snprintf(path, sizeof path, "/ssh:h:/n%d", i);
        CHECK(dircache_put(path, listing, message, sizeof message) == 0);
    }
    CHECK(dircache_get("/ssh:h:/n0") == NULL);
    CHECK(dircache_get("/ssh:h:/n1") == NULL);
    CHECK(dircache_get("/ssh:h:/n2") != NULL);
    snprintf(path, sizeof path, "/ssh:h:/n%d", DIRCACHE_DIRS + 1);
    CHECK(dircache_get(path) != NULL);
    dircache_forget_all();
}


static void
test_complete(void)
{
    char message[256];
    char out[1024];

    dircache_forget_all();
    dircache_set_want(want, NULL);

    /* A directory which is not there is asked for, and nothing is given. */
    wanted_count = 0;
    complete("/ssh:h:/d/a", 0, out, sizeof out);
    CHECK(out[0] == '\0');
    CHECK(wanted_count == 1 && strcmp(wanted, "/ssh:h:/d/") == 0);
    CHECK(dircache_put("/ssh:h:/d", listing, message, sizeof message) == 0);
    complete("/ssh:h:/d/a", 0, out, sizeof out);
    CHECK(strcmp(out, "/ssh:h:/d/alpha.txt") == 0);
    complete("/ssh:h:/d/", 0, out, sizeof out);
    CHECK_TEXT(out, "/ssh:h:/d/alpha.txt|/ssh:h:/d/dangling|"
               "/ssh:h:/d/dirlink/|/ssh:h:/d/link|/ssh:h:/d/sub/");
    complete("/ssh:h:/d/", 1, out, sizeof out);
    CHECK_TEXT(out, "/ssh:h:/d/dirlink/|/ssh:h:/d/sub/");
    complete("/ssh:h:/d/.", 0, out, sizeof out);
    CHECK(strcmp(out, "/ssh:h:/d/.hidden") == 0);
    complete("/ssh:h:~", 0, out, sizeof out);
    CHECK_TEXT(out, "/ssh:h:~/");
    CHECK(wanted_count == 1);

    /* A directory which could not be read gives nothing, and no new ask. */
    CHECK(dircache_put("/ssh:h:/bad", "!No such file or directory\n", message,
                       sizeof message) == 0);
    complete("/ssh:h:/bad/x", 0, out, sizeof out);
    CHECK(out[0] == '\0' && wanted_count == 1);
    dircache_set_want(NULL, NULL);
    dircache_forget_all();
}


static void
test_miss(void)
{
    char message[256];

    /* A call which needs a directory that is not there asks for it, and the
     * person who waits is told once, after a directory has been given. */
    dircache_set_want(want, NULL);
    wanted_count = 0;
    dircache_take_ready();
    CHECK(dircache_take_ready() == 0);
    dircache_miss("/ssh:h:/missing/");
    CHECK(wanted_count == 1);
    CHECK(strcmp(wanted, "/ssh:h:/missing/") == 0);
    CHECK(dircache_take_ready() == 0);
    CHECK(dircache_put("/ssh:h:/missing/", listing, message,
                       sizeof message) == 0);
    CHECK(dircache_take_ready() == 1);
    CHECK(dircache_take_ready() == 0);
    dircache_set_want(NULL, NULL);
    dircache_miss("/ssh:h:/nobody/");
    CHECK(wanted_count == 1);
    CHECK(dircache_take_ready() == 0);
}


int
main(void)
{
    services_start();
    test_put_and_stat();
    test_errors_and_forget();
    test_oldest_is_dropped();
    test_complete();
    test_miss();
    services_stop();
    if (failures != 0) {
        printf("test_dircache: %d checks failed\n", failures);

        return 1;
    }
    printf("test_dircache: all checks passed\n");

    return 0;
}
