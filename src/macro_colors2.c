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


/* Give a role two colors and keep the choice in the configuration, as the
 * colors themselves: "X11::name" where X11 has a name for the color, else
 * "#rrggbb".  The role has exactly these colors: the table has them in two of
 * its entries (colors_set_role). */
static void
set_rgb_role(struct session_env *env, int role, const struct rgb *foreground,
             const struct rgb *background)
{
    char key[160];
    char value[96];
    char first[40];
    char second[40];

    colors_set_role(&env->scheme, colors_role_of(role), foreground,
                    background);
    snprintf(key, sizeof key, KEY_PREFIX "%s",
             colors_role_name(colors_role_of(role)));
    colors_format_name(foreground, first, sizeof first);
    colors_format_name(background, second, sizeof second);
    snprintf(value, sizeof value, "%s %s", first, second);
    config_set(&env->config, key, value);
    env->palette_serial++;
}


/* color_set_role (role, foreground, background): give a role two colors of the
 * palette which the cells name (numbers 0 to 255), keep the choice in the
 * configuration (colors::role::NAME) and draw the display again.  Returns
 * true, or false with a message for a role which does not exist or a number
 * outside 0 to 255.  The color selector works with the color table instead
 * (color_role_set). */
static int
prim_color_set_role(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;
    int64_t fg = macro_arg_int(call, 1);
    int64_t bg = macro_arg_int(call, 2);
    struct rgb foreground;
    struct rgb background;

    if (env == NULL) {
        return macro_return_bool(call, false);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_bool(call, false);
    }
    if (fg < 0 || fg >= COLOR_LIMIT || bg < 0 || bg >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_bool(call, false);
    }
    foreground = colors_rgb(&env->scheme, conv_uint(fg));
    background = colors_rgb(&env->scheme, conv_uint(bg));
    set_rgb_role(env, role, &foreground, &background);

    return macro_return_bool(call, true);
}


/* color_table_set (entry, color): set an entry of the color table (0 to 255)
 * to a color, #rrggbb, #rgb or X11::name, so that any color can be selected.
 * The roles which use the entry have the new color, and their choice is kept
 * in the configuration.  Returns 1, or 0 with a message for a bad entry, a bad
 * color, or a color which another entry has (the table has 256 different
 * colors). */
static int
prim_color_table_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t entry = macro_arg_int(call, 0);
    struct rgb color;
    int role;

    if (env == NULL) {
        return macro_return_bool(call, false);
    }
    if (entry < 0 || entry >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_bool(call, false);
    }
    if (colors_parse_color(macro_arg_string(call, 1), &color) != 0) {
        complain(call, "A color is #rrggbb, #rgb or X11::name.");

        return macro_return_bool(call, false);
    }
    if (colors_table_set(&env->scheme, conv_uint(entry), &color) != 0) {
        complain(call, "Another entry of the table has that color.");

        return macro_return_bool(call, false);
    }
    for (role = 0; role < ROLE_COUNT; role++) {
        enum color_role r = colors_role_of(role);

        if (colors_role_entry(&env->scheme, r, 0) == conv_uint(entry) ||
            colors_role_entry(&env->scheme, r, 1) == conv_uint(entry)) {
            struct rgb fg;
            struct rgb bg;

            colors_get_role(&env->scheme, r, &fg, &bg);
            set_rgb_role(env, role, &fg, &bg);
        }
    }
    env->palette_serial++;

    return macro_return_bool(call, true);
}


/* color_role_set (role, foreground, background): give a role two entries of
 * the color table (0 to 255), keep the choice in the configuration and draw
 * the display again.  The color selector of the command Color uses it.
 * Returns 1, or 0 with a message for a bad role or entry. */
static int
prim_color_role_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;
    int64_t fg = macro_arg_int(call, 1);
    int64_t bg = macro_arg_int(call, 2);
    struct rgb foreground;
    struct rgb background;

    if (env == NULL) {
        return macro_return_bool(call, false);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_bool(call, false);
    }
    if (fg < 0 || fg >= COLOR_LIMIT || bg < 0 || bg >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_bool(call, false);
    }
    foreground = colors_table_rgb(&env->scheme, conv_uint(fg));
    background = colors_table_rgb(&env->scheme, conv_uint(bg));
    set_rgb_role(env, role, &foreground, &background);

    return macro_return_bool(call, true);
}


/* color_table (entry, color): the color of an entry of the color table (0 to
 * 255) as #rrggbb.  Returns 1, or 0 for an entry out of range. */
static int
prim_color_table(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t entry = macro_arg_int(call, 0);
    struct rgb color;
    char text[8];

    if (env == NULL || entry < 0 || entry >= COLOR_LIMIT) {
        return macro_return_bool(call, false);
    }
    color = colors_table_rgb(&env->scheme, conv_uint(entry));
    colors_format_color(&color, text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* The DOS color (0 to 15) of the scheme which is nearest to a palette number
 * (0 to 255), by the squared distance of the channels. */
static int
nearest_dos(const struct session_env *env, int64_t number, int table)
{
    struct rgb wanted = table != 0 ?
        colors_table_rgb(&env->scheme, conv_uint(number)) :
        colors_rgb(&env->scheme, conv_uint(number));
    long best_distance = -1;
    int best = 0;
    int i;

    for (i = 0; i < DOS_COLORS; i++) {
        struct rgb c = colors_rgb(&env->scheme, conv_uint(i));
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
syntax_roles(struct macro_call *call, int table)
{
    struct session_env *env = need_env(call);
    int64_t background = macro_arg_int(call, 0);
    int64_t text = macro_arg_int(call, 1);
    int chosen[ROLEPICK_COUNT];
    struct rgb background_color;
    int i;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (background < 0 || background >= COLOR_LIMIT || text < 0 ||
        text >= COLOR_LIMIT) {
        complain(call, "Invalid color: must be 0-255");

        return macro_return_int(call, 0);
    }
    if (rolepick_choose(nearest_dos(env, background, table),
                        nearest_dos(env, text, table),
                        chosen) != 0) {
        return macro_return_int(call, 0);
    }
    background_color = table != 0 ?
        colors_table_rgb(&env->scheme, conv_uint(background)) :
        colors_rgb(&env->scheme, conv_uint(background));
    for (i = 0; i < ROLEPICK_COUNT; i++) {
        int role = colors_role_find(rolepick_name(i));

        if (role >= 0) {
            struct rgb text_color = colors_rgb(&env->scheme,
                                               conv_uint(chosen[i]));

            set_rgb_role(env, role, &text_color, &background_color);
        }
    }

    return macro_return_int(call, 1);
}


static int
prim_color_syntax_roles(struct macro_call *call)
{
    return syntax_roles(call, 0);
}


/* color_syntax_table (background, text): as color_syntax_roles, with entries
 * of the color table (0 to 255) for the background and the text color. */
static int
prim_color_syntax_table(struct macro_call *call)
{
    return syntax_roles(call, 1);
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
        return macro_return_bool(call, false);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_bool(call, false);
    }
    if (colors_parse_style(macro_arg_string(call, 1), &attr) != 0) {
        complain(call, "A style is bold, italic, underline or plain.");

        return macro_return_bool(call, false);
    }
    colors_set_style(&env->scheme, colors_role_of(role), attr);
    env->palette_serial++;

    return macro_return_bool(call, true);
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
        return macro_return_bool(call, false);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_bool(call, false);
    }
    colors_format_style(colors_role_attr(&env->scheme, colors_role_of(role)),
                        text, sizeof text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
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


/* color_role_entry (role, background): the entry of the color table (0 to
 * 255) which the role uses for its foreground (background is 0) or for its
 * background (background is not 0), so that a color can be taken from a role.
 * Returns the entry, or -1 with a message for a role which does not exist. */
static int
prim_color_role_entry(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role;

    if (env == NULL) {
        return macro_return_int(call, -1);
    }
    role = role_arg(call, 0);
    if (role < 0) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, conv_uint_to_int(
        colors_role_entry(&env->scheme, conv_uint(role),
                          macro_arg_int(call, 1) != 0)));
}


/* color_role_list (index, name): the name of the role with that number (from
 * zero, the order of the color selector).  Returns 1, or 0 when there is no
 * role with that number. */
static int
prim_color_role_list(struct macro_call *call)
{
    int64_t index = macro_arg_int(call, 0);

    if (index < 0 || index >= ROLE_COUNT) {
        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 1, colors_role_name(
            colors_role_of(conv_uint_to_int(conv_uint(index))))) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* color_name (entry, name): the name of a palette color (0 to 255) as the
 * dialogs show it: its X11 name when it has one, else #rrggbb.  Returns true,
 * or false for an entry out of range. */
static int
prim_color_name(struct macro_call *call)
{
    int64_t entry = macro_arg_int(call, 0);
    char text[40];

    if (entry < 0 || entry >= COLOR_LIMIT) {
        return macro_return_bool(call, false);
    }
    colors_format_name(&colors_active()->table[conv_uint(entry)], text,
                       sizeof text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "color_role_entry", "si", prim_color_role_entry },
    { "color_role_list", "iS", prim_color_role_list },
    { "color_set_role", "sii", prim_color_set_role },
    { "color_syntax_roles", "ii", prim_color_syntax_roles },
    { "color_syntax_table", "ii", prim_color_syntax_table },
    { "color_table_set", "is", prim_color_table_set },
    { "color_role_set", "sii", prim_color_role_set },
    { "color_table", "iS", prim_color_table },
    { "color_overrides_clear", "", prim_color_overrides_clear },
    { "color_style", "ss", prim_color_style },
    { "color_style_get", "sS", prim_color_style_get },
    { "color_scheme_list", "iS", prim_color_scheme_list },
    { "color_name", "iS", prim_color_name }
};


int
macro_colors2_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
