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
 * More primitives for the colors.  See macro_colors2.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_colors2.h"

#include "colors.h"
#include "config.h"
#include "rolepick.h"
#include "conv.h"

#include <dirent.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY_PREFIX "colors::role::"
#define KEY_PREFIX_LENGTH (sizeof KEY_PREFIX - 1)
#define DOS_COLORS 16
#define COLOR_LIMIT 256


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* Whether an entry of the configuration is the override of a role. */
static int
is_override(const struct config_entry *entry)
{
    return entry->kind == CONFIG_ENTRY_VALUE && entry->key != NULL &&
        strncmp(entry->key, KEY_PREFIX, KEY_PREFIX_LENGTH) == 0;
}


size_t
macro_colors2_apply(struct session_env *env, char *message, size_t size)
{
    size_t bad = 0;
    size_t i;

    message[0] = '\0';
    for (i = 0; i < env->config.count; i++) {
        const struct config_entry *entry = &env->config.entries[i];
        int role;
        struct rgb fg;
        struct rgb bg;
        enum colors_override kind;

        if (is_override(entry) == 0) {
            continue;
        }
        role = colors_role_find(entry->key + KEY_PREFIX_LENGTH);
        if (role < 0) {
            if (bad == 0) {
                snprintf(message, size, "%s: '%s' is not a color role.",
                         entry->key, entry->key + KEY_PREFIX_LENGTH);
            }
            bad++;
            continue;
        }
        kind = colors_parse_override(entry->value, &fg, &bg);
        if (kind == COLORS_OVERRIDE_BAD) {
            if (bad == 0) {
                snprintf(message, size, "%s: '%s' is not two colors.",
                         entry->key, entry->value);
            }
            bad++;
        } else if (kind == COLORS_OVERRIDE_OK) {
            colors_set_role(&env->scheme, colors_role_of(role), &fg, &bg);
        }
    }
    env->palette_serial++;

    return bad;
}


size_t
macro_colors2_clear(struct session_env *env)
{
    size_t cleared = 0;
    size_t i;

    for (i = 0; i < env->config.count; i++) {
        const struct config_entry *entry = &env->config.entries[i];

        if (is_override(entry) != 0 && strcmp(entry->value, "none") != 0) {
            char key[160];

            snprintf(key, sizeof key, "%s", entry->key);
            config_set(&env->config, key, "none");
            cleared++;
        }
    }

    return cleared;
}


/* Put a name in the list unless it is there; returns the new count. */
static size_t
add_name(char (*names)[COLORS_NAME_MAX], size_t count, const char *name)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (strcmp(names[i], name) == 0) {
            return count;
        }
    }
    if (count >= COLORS2_SCHEMES_MAX) {
        return count;
    }
    snprintf(names[count], COLORS_NAME_MAX, "%s", name);

    return count + 1;
}


static int
name_order(const void *a, const void *b)
{
    return strcmp(a, b);
}


size_t
macro_colors2_schemes(const struct session_env *env,
                      char (*names)[COLORS_NAME_MAX])
{
    size_t count = 0;
    size_t first;
    size_t d;

    count = add_name(names, count, "default");
    first = count;
    for (d = 0; d < env->dir_count; d++) {
        char path[PATH_MAX + 16];
        DIR *dir;
        const struct dirent *entry;

        snprintf(path, sizeof path, "%s/schemes", env->dirs[d]);
        dir = opendir(path);
        if (dir == NULL) {
            continue;
        }
        while ((entry = readdir(dir)) != NULL) {
            size_t length = strlen(entry->d_name);
            char name[COLORS_NAME_MAX];

            if (length <= 7 || length - 7 >= sizeof name ||
                strcmp(entry->d_name + length - 7, ".scheme") != 0) {
                continue;
            }
            memcpy(name, entry->d_name, length - 7);
            name[length - 7] = '\0';
            if (colors_name_good(name) != 0) {
                count = add_name(names, count, name);
            }
        }
        closedir(dir);
    }
    qsort(names + first, count - first, COLORS_NAME_MAX, name_order);

    return count;
}


/* The role of a primitive argument, or -1 after a message. */
static int
role_arg(struct macro_call *call, int index)
{
    int role = colors_role_find(macro_arg_string(call, conv_size(index)));

    if (role < 0) {
        char text[160];

        snprintf(text, sizeof text, "'%s' is not a color role.",
                 macro_arg_string(call, conv_size(index)));
        complain(call, text);
    }

    return role;
}


static int64_t
to_count(size_t count)
{
    return count > INT32_MAX ? INT32_MAX : conv_i64(count);
}


static struct session_env *
need_env(struct macro_call *call)
{
    struct session_env *env = macro_config_attached();

    if (env == NULL) {
        complain(call, "There is no configuration in this editor.");
    }

    return env;
}


/* Give a role two colors of the palette (numbers 0 to 255) and keep the choice
 * in the configuration, as the colors themselves: "X11::name" where X11 has a
 * name for the color, else "#rrggbb". */
static void
set_palette_role(struct session_env *env, int role, int64_t fg, int64_t bg)
{
    struct rgb foreground = env->scheme.palette[fg];
    struct rgb background = env->scheme.palette[bg];
    char key[160];
    char value[96];
    char first[40];
    char second[40];

    colors_set_role(&env->scheme, colors_role_of(role), &foreground,
                    &background);
    snprintf(key, sizeof key, KEY_PREFIX "%s",
             colors_role_name(colors_role_of(role)));
    colors_format_name(&foreground, first, sizeof first);
    colors_format_name(&background, second, sizeof second);
    snprintf(value, sizeof value, "%s %s", first, second);
    config_set(&env->config, key, value);
    env->palette_serial++;
}


/* color_set_role (role, foreground, background): give a role two colors of the
 * palette (numbers 0 to 255; 0 to 15 are the DOS colors), keep the choice in
 * the configuration (colors::role::NAME) and draw the display again.  Returns
 * 1, or 0 with a message for a role which does not exist or a number outside
 * 0 to 255. */
static int
prim_color_set_role(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;
    int64_t fg = macro_arg_int(call, 1);
    int64_t bg = macro_arg_int(call, 2);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_int(call, 0);
    }
    if (fg < 0 || fg >= COLOR_LIMIT || bg < 0 || bg >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_int(call, 0);
    }
    set_palette_role(env, role, fg, bg);

    return macro_return_int(call, 1);
}


/* The DOS color (0 to 15) of the scheme which is nearest to a palette number
 * (0 to 255), by the squared distance of the channels. */
static int
nearest_dos(const struct session_env *env, int64_t number)
{
    struct rgb wanted = colors_rgb(&env->scheme, conv_uint(number));
    long best_distance = -1;
    int best = 0;
    int i;

    for (i = 0; i < DOS_COLORS; i++) {
        struct rgb c = env->scheme.palette[i];
        int dr = c.red - wanted.red;
        int dg = c.green - wanted.green;
        int db = c.blue - wanted.blue;
        long distance = dr * dr + dg * dg + db * db;

        if (best_distance < 0 || distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }

    return best;
}


/* color_syntax_roles (background, text): choose the colors of the roles of
 * the languages (comment, string, keyword, number, character, preprocessor)
 * for a text with this palette background (0 to 255) and text color: each
 * differs from the background, from the text, from the roles before it, and
 * can be read on the background (src/rolepick.h).  The roles get the
 * background and are kept in the configuration like the others.  Returns 1,
 * or 0 with a message for a number outside 0 to 15. */
static int
prim_color_syntax_roles(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t background = macro_arg_int(call, 0);
    int64_t text = macro_arg_int(call, 1);
    int chosen[ROLEPICK_COUNT];
    int i;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (background < 0 || background >= COLOR_LIMIT || text < 0 ||
        text >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_int(call, 0);
    }
    if (rolepick_choose(nearest_dos(env, background), nearest_dos(env, text),
                        chosen) != 0) {
        return macro_return_int(call, 0);
    }
    for (i = 0; i < ROLEPICK_COUNT; i++) {
        int role = colors_role_find(rolepick_name(i));

        if (role >= 0) {
            set_palette_role(env, role, chosen[i], background);
        }
    }

    return macro_return_int(call, 1);
}


/* color_overrides_clear (): forget the choices of the command Color; the
 * roles have the colors of the scheme file after the scheme is read again
 * (color_scheme (color_scheme_name)).  Returns how many were forgotten. */
static int
prim_color_overrides_clear(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, to_count(macro_colors2_clear(env)));
}


/* color_style (role, style): set the style of a role: words of bold, italic,
 * underline and plain.  Returns 1, or 0 with a message. */
static int
prim_color_style(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;
    uint8_t attr = 0;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_int(call, 0);
    }
    if (colors_parse_style(macro_arg_string(call, 1), &attr) != 0) {
        complain(call, "A style is bold, italic, underline or plain.");

        return macro_return_int(call, 0);
    }
    colors_set_style(&env->scheme, colors_role_of(role), attr);
    env->palette_serial++;

    return macro_return_int(call, 1);
}


/* color_style_get (role, style): the style of a role as words.  Returns 1, or
 * 0 for a role which does not exist. */
static int
prim_color_style_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;
    char text[32];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_int(call, 0);
    }
    colors_format_style(colors_role_attr(&env->scheme, colors_role_of(role)),
                        text, sizeof text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* color_scheme_list (index, name): the name of the scheme with that number
 * (from zero; "default" is first, then the files in order).  Returns 1, or 0
 * when there is no scheme with that number. */
static int
prim_color_scheme_list(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char (*names)[COLORS_NAME_MAX];
    int64_t index = macro_arg_int(call, 0);
    size_t count;
    int result = 0;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    names = malloc(sizeof *names * COLORS2_SCHEMES_MAX);
    if (names == NULL) {
        complain(call, "Out of memory.");

        return macro_return_int(call, 0);
    }
    count = macro_colors2_schemes(env, names);
    if (index >= 0 && conv_u64(index) < count) {
        if (macro_out_string(call, 1, names[index]) != 0) {
            free(names);

            return 1;
        }
        result = 1;
    }
    free(names);

    return macro_return_int(call, result);
}


static const struct macro_primitive primitives[] = {
    { "color_set_role", "sii", prim_color_set_role },
    { "color_syntax_roles", "ii", prim_color_syntax_roles },
    { "color_overrides_clear", "", prim_color_overrides_clear },
    { "color_style", "ss", prim_color_style },
    { "color_style_get", "sS", prim_color_style_get },
    { "color_scheme_list", "iS", prim_color_scheme_list }
};


int
macro_colors2_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
