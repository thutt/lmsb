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
 * The X11 front end: one top level window which shows the screen of cells.
 * Text is drawn with Xft, so that any font which fontconfig knows can be
 * used.  Lines, boxes and blocks are drawn by boxdraw.c.
  */

#define _POSIX_C_SOURCE 200809L

#include "frontend.h"

#include "boxdraw.h"
#include "charwidth.h"
#include "colors.h"
#include "damage.h"
#include "fontface.h"
#include "mouse.h"
#include "conv.h"
#include "ctldraw.h"

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <fontconfig/fontconfig.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FALLBACK_MAX 8
#define MISSING_MAX 64
#define MINIMUM_COLUMNS 20
#define MINIMUM_ROWS 5
#define SELECTION_POLLS 10
#define SELECTION_POLL_MS 50


struct frontend {
    Display *display;
    int screen_number;
    Window window;
    Visual *visual;
    Colormap colormap;
    XftDraw *draw;
    XftFont *font;
    XftFont *bold;              /* A bold face, or NULL: draw twice. */
    int wait_fds[FE_WAIT_MAX];  /* Descriptors to wait for as well. */
    size_t wait_count;
    XftFont *fallback[FALLBACK_MAX];
    int fallback_count;
    FcChar32 missing[MISSING_MAX];
    int missing_count;
    struct rgb palette[TABLE_COUNT];    /* The color table. */
    XftColor colours[TABLE_COUNT];
    struct screen_colors colors;    /* The roles (colors.h). */
    unsigned long epoch;        /* colors_epoch() when the cells were drawn. */
    int colours_ready;
    char family[128];
    double size;
    int cell_width;
    int cell_height;
    int baseline;
    int width;
    int height;
    struct screen *screen;
    struct cell_cache cache;    /* The cells which the picture shows. */
    struct screen_control *drawn;   /* The controls which are painted. */
    int drawn_count;
    Pixmap picture;             /* What the window shows, kept off screen. */
    struct damage exposed;      /* The part of the window to copy again. */
    Atom delete_atom;
    XIM input_method;
    XIC input_context;
    unsigned int alt_mask;
    unsigned int numlock_mask;
    struct draw_stats stats;
    struct draw_stats stats_written;
    char *stats_path;           /* LMSB_DRAW_STATS: a file for the counters. */
    struct mouse_clicks clicks; /* The last press, for double clicks. */
    int hover_column;           /* The cell of the last hover, or -1. */
    int hover_row;
    unsigned long double_click_ms;
    unsigned char *selection[2];    /* What the program offers (mouse.h). */
    size_t selection_length[2];
    Atom atom_clipboard;
    Atom atom_utf8;
    Atom atom_targets;
    Atom atom_text;
    Atom atom_property;
    Atom atom_incr;
};

/* What the box drawing code needs to fill a rectangle in one cell. */
struct cell_target {
    struct frontend *fe;
    int x;
    int y;
    int fg;
    int bg;
};


static void
close_fallbacks(struct frontend *fe)
{
    int i;

    for (i = 0; i < fe->fallback_count; i++) {
        XftFontClose(fe->display, fe->fallback[i]);
    }
    fe->fallback_count = 0;
    fe->missing_count = 0;
}


/* True if the font has the characters of ordinary text. */
static int
has_text_letters(Display *display, XftFont *font)
{
    FcChar32 letter;

    for (letter = ' '; letter <= '~'; letter++) {
        if (XftCharExists(display, font, letter) == 0) {
            return 0;
        }
    }

    return 1;
}


/*
 * Open the font for the family at the size.  Returns NULL if fontconfig
 * would have to use another family, or if the font cannot be opened.
 */
static XftFont *
open_family(struct frontend *fe, const char *family, double size)
{
    FcPattern *pattern;
    FcPattern *matched;
    FcResult result;
    FcChar8 *found = NULL;
    XftFont *font;
    char name[128];

    pattern = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, family, FC_SIZE,
                             FcTypeDouble, size, NULL);
    if (pattern == NULL) {
        return NULL;
    }
    matched = XftFontMatch(fe->display, fe->screen_number, pattern, &result);
    FcPatternDestroy(pattern);
    if (matched == NULL) {
        return NULL;
    }

    name[0] = '\0';
    if (FcPatternGetString(matched, FC_FAMILY, 0, &found) == FcResultMatch) {
        snprintf(name, sizeof name, "%s", found);
    }
    if (strcasecmp(name, family) != 0) {
        FcPatternDestroy(matched);

        return NULL;
    }
    font = XftFontOpenPattern(fe->display, matched);
    if (font == NULL) {
        FcPatternDestroy(matched);

        return NULL;
    }
    if (has_text_letters(fe->display, font) == 0) {
        XftFontClose(fe->display, font);

        return NULL;
    }

    return font;
}


/*
 * Open the bold face of the family at the size.  Returns NULL when
 * fontconfig has no bold face of that family (it would give a regular face or
 * another family), in which case the text is drawn bold by drawing it twice,
 * one pixel apart (see fontface.h).
 */
static XftFont *
open_bold(struct frontend *fe, const char *family, double size)
{
    FcPattern *pattern;
    FcPattern *matched;
    FcResult result;
    FcChar8 *found = NULL;
    int weight = 0;
    char name[128];
    XftFont *font;

    pattern = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, family, FC_SIZE,
                             FcTypeDouble, size, FC_WEIGHT, FcTypeInteger,
                             FC_WEIGHT_BOLD, NULL);
    if (pattern == NULL) {
        return NULL;
    }
    matched = XftFontMatch(fe->display, fe->screen_number, pattern, &result);
    FcPatternDestroy(pattern);
    if (matched == NULL) {
        return NULL;
    }
    name[0] = '\0';
    if (FcPatternGetString(matched, FC_FAMILY, 0, &found) == FcResultMatch) {
        snprintf(name, sizeof name, "%s", found);
    }
    if (FcPatternGetInteger(matched, FC_WEIGHT, 0, &weight) != FcResultMatch) {
        weight = 0;
    }
    if (fontface_bold_usable(family, name, weight) == 0) {
        FcPatternDestroy(matched);

        return NULL;
    }
    font = XftFontOpenPattern(fe->display, matched);
    if (font == NULL) {
        FcPatternDestroy(matched);
    }

    return font;
}


/* Work out the size of a cell from the font. */
static void
measure_font(struct frontend *fe)
{
    FcChar32 digit;
    XGlyphInfo info;
    int widest = 1;

    for (digit = '0'; digit <= '9'; digit++) {
        XftTextExtents32(fe->display, fe->font, &digit, 1, &info);
        if (info.xOff > widest) {
            widest = info.xOff;
        }
    }
    fe->cell_width = widest;
    fe->cell_height = fe->font->height;
    fe->baseline = fe->font->ascent +
        (fe->font->height - fe->font->ascent - fe->font->descent) / 2;
}


static void
set_size_hints(struct frontend *fe)
{
    XSizeHints *hints = XAllocSizeHints();

    if (hints == NULL) {
        return;
    }
    hints->flags = PResizeInc | PMinSize | PBaseSize;
    hints->width_inc = fe->cell_width;
    hints->height_inc = fe->cell_height;
    hints->min_width = MINIMUM_COLUMNS * fe->cell_width;
    hints->min_height = MINIMUM_ROWS * fe->cell_height;
    hints->base_width = 0;
    hints->base_height = 0;
    XSetWMNormalHints(fe->display, fe->window, hints);
    XFree(hints);
}


static void
invalidate(struct frontend *fe)
{
    cell_cache_forget(&fe->cache);
}


/* Make the picture as large as the window, blank.  The window shows a copy
 * of the picture, so that it can be exposed again (after a move, or when a
 * window above it goes away) without drawing a cell again: the cells are
 * drawn into the picture only when they change, and a part of the picture
 * is copied to the window in one request.  Returns zero on success. */
static int
make_picture(struct frontend *fe)
{
    unsigned int width = fe->width > 1 ? conv_uint(fe->width) : 1;
    unsigned int height = fe->height > 1 ? conv_uint(fe->height) : 1;
    Pixmap picture = XCreatePixmap(fe->display, fe->window, width, height,
                                   conv_uint(DefaultDepth(
                                       fe->display, fe->screen_number)));

    if (picture == None) {
        return -1;
    }
    if (fe->picture != None) {
        XFreePixmap(fe->display, fe->picture);
    }
    fe->picture = picture;
    XftDrawChange(fe->draw, picture);
    XftDrawRect(fe->draw, &fe->colours[fe->colors.role_bg[ROLE_TEXT]], 0, 0,
                width, height);

    return 0;
}


/* Make the screen and the record of what is shown fit the window. */
static int
fit_screen(struct frontend *fe)
{
    int columns = fe->width / fe->cell_width;
    int rows = fe->height / fe->cell_height;
    if (columns < 1) {
        columns = 1;
    }
    if (rows < 1) {
        rows = 1;
    }
    if (screen_resize(fe->screen, columns, rows) != 0) {
        return -1;
    }
    if (cell_cache_resize(&fe->cache, columns, rows) != 0 ||
        make_picture(fe) != 0) {
        return -1;
    }
    damage_add(&fe->exposed, 0, 0, fe->width, fe->height);

    return 0;
}


/* The font which has the character: the main one, or one borrowed. */
static XftFont *
font_for(struct frontend *fe, FcChar32 ch)
{
    FcCharSet *set;
    FcPattern *pattern;
    FcPattern *matched;
    FcResult result;
    XftFont *font;
    int i;

    if (XftCharExists(fe->display, fe->font, ch)) {
        return fe->font;
    }
    for (i = 0; i < fe->missing_count; i++) {
        if (fe->missing[i] == ch) {
            return NULL;
        }
    }
    for (i = 0; i < fe->fallback_count; i++) {
        if (XftCharExists(fe->display, fe->fallback[i], ch)) {
            return fe->fallback[i];
        }
    }

    set = FcCharSetCreate();
    FcCharSetAddChar(set, ch);
    pattern = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, fe->family,
                             FC_SIZE, FcTypeDouble, fe->size, NULL);
    FcPatternAddCharSet(pattern, FC_CHARSET, set);
    FcPatternAddInteger(pattern, FC_SPACING, FC_MONO);
    matched = XftFontMatch(fe->display, fe->screen_number, pattern, &result);
    FcCharSetDestroy(set);
    FcPatternDestroy(pattern);
    font = matched != NULL ? XftFontOpenPattern(fe->display, matched) : NULL;
    if (font == NULL && matched != NULL) {
        FcPatternDestroy(matched);
    }

    if (font != NULL && XftCharExists(fe->display, font, ch) &&
        fe->fallback_count < FALLBACK_MAX) {
        fe->fallback[fe->fallback_count] = font;
        fe->fallback_count++;

        return font;
    }
    if (font != NULL) {
        XftFontClose(fe->display, font);
    }
    if (fe->missing_count < MISSING_MAX) {
        fe->missing[fe->missing_count] = ch;
        fe->missing_count++;
    }

    return NULL;
}


/* One of the three channels of a color. */
static unsigned int
mix_part(const struct rgb *color, int channel)
{
    if (channel == 0) {
        return color->red;
    }

    return channel == 1 ? color->green : color->blue;
}


static void
fill_rectangle(void *context, int x, int y, int width, int height,
               int percent)
{
    struct cell_target *target = context;
    struct frontend *fe = target->fe;
    XftColor mixed;
    XRenderColor rc;
    int i;
    unsigned int channel[3];
    unsigned int weight = conv_uint(percent);

    if (percent >= 100) {
        XftDrawRect(fe->draw, &fe->colours[target->fg], target->x + x,
                    target->y + y, conv_uint(width), conv_uint(height));

        return;
    }
    for (i = 0; i < 3; i++) {
        channel[i] = (mix_part(&fe->palette[target->fg], i) * weight +
                      mix_part(&fe->palette[target->bg], i) *
                      (100 - weight)) / 100;
    }
    rc.red = (channel[0] * 257) & 0xffffu;
    rc.green = (channel[1] * 257) & 0xffffu;
    rc.blue = (channel[2] * 257) & 0xffffu;
    rc.alpha = 0xffff;
    if (XftColorAllocValue(fe->display, fe->visual, fe->colormap, &rc,
                           &mixed)) {
        XftDrawRect(fe->draw, &mixed, target->x + x, target->y + y,
                    conv_uint(width), conv_uint(height));
        XftColorFree(fe->display, fe->visual, fe->colormap, &mixed);
    }
}


/* Draw one glyph with its origin at x, bold if asked: with the bold face
 * when there is one which has the character, else twice, one pixel apart. */
static void
draw_code(struct frontend *fe, FcChar32 code, XftColor *colour, int bold,
          int x, int y)
{
    XftFont *font = font_for(fe, code);
    int twice = bold;

    if (font == NULL) {
        font = fe->font;
    }
    if (bold != 0 && font == fe->font && fe->bold != NULL &&
        XftCharExists(fe->display, fe->bold, code)) {
        font = fe->bold;
        twice = 0;
    }
    XftDrawString32(fe->draw, colour, font, x, y + fe->baseline, &code, 1);
    if (twice != 0) {
        XftDrawString32(fe->draw, colour, font, x + 1, y + fe->baseline,
                        &code, 1);
    }
}


/* The metrics of a glyph in the font which draws it. */
static void
glyph_extents(struct frontend *fe, FcChar32 code, XGlyphInfo *info)
{
    XftFont *font = font_for(fe, code);

    XftTextExtents32(fe->display, font != NULL ? font : fe->font, &code, 1,
                     info);
}


/* The pixels by which a glyph is moved down so that its ink is in the cell
 * (negative: up). */
static int
mark_shift(const struct frontend *fe, const XGlyphInfo *info)
{
    int top = fe->baseline - info->y;
    int bottom = top + info->height;

    if (top < 0) {
        return -top;
    }
    if (bottom > fe->cell_height) {
        return fe->cell_height - bottom;
    }

    return 0;
}


/*
 * Draw the character of a cell, and its combining marks, clipped to the cell,
 * so that a face which is wider than the cell does not spill into the next
 * one.  "start" is the left edge of the character and "width" its width in
 * pixels (two cells for a wide one, of which each cell shows its half).  A
 * wide glyph is centered in the two cells.  The fonts place their combining
 * marks in different ways (and Xft does not shape the text), so a mark is
 * placed by its ink: centered over the character, and moved down or up when
 * it would leave the cell.
 */
static void
draw_glyph(struct frontend *fe, const struct cell *cell, int x, int y,
           int start, int width)
{
    FcChar32 code = cell->ch & ~SCREEN_TAIL;
    XftColor *colour = &fe->colours[fe->colors.role_fg[cell->role]];
    int bold = (cell->attr & CELL_BOLD) != 0;
    int origin = start;
    XGlyphInfo info;
    XRectangle clip;
    int clipped;
    int i;

    if (width > fe->cell_width) {
        glyph_extents(fe, code, &info);
        if (info.xOff < width) {
            origin += (width - info.xOff) / 2;
        }
    }
    clip.x = 0;
    clip.y = 0;
    clip.width = conv_uint(fe->cell_width) & 0xffffu;
    clip.height = conv_uint(fe->cell_height) & 0xffffu;
    /* A plain character of the main face needs no clip, which saves a
     * request for almost every cell. */
    clipped = bold != 0 || width > fe->cell_width || cell->mark[0] != 0 ||
        font_for(fe, code) != fe->font;
    if (clipped != 0) {
        XftDrawSetClipRectangles(fe->draw, x, y, &clip, 1);
    }
    if (code != ' ') {
        draw_code(fe, code, colour, bold, origin, y);
    }
    for (i = 0; i < SCREEN_MARKS && cell->mark[i] != 0; i++) {
        FcChar32 mark = cell->mark[i];

        glyph_extents(fe, mark, &info);
        draw_code(fe, mark, colour, bold,
                  start + (width - info.width) / 2 + info.x,
                  y + mark_shift(fe, &info));
    }
    if (clipped != 0) {
        XftDrawSetClip(fe->draw, NULL);
    }
}


static void
draw_cell(void *context, int column, int row, const struct cell *cell)
{
    struct frontend *fe = context;
    struct cell_target target;
    uint32_t code = cell->ch & ~SCREEN_TAIL;
    int x = column * fe->cell_width;
    int y = row * fe->cell_height;
    int start = x;
    int width = fe->cell_width;

    XftDrawRect(fe->draw, &fe->colours[fe->colors.role_bg[cell->role]], x, y,
                conv_uint(fe->cell_width), conv_uint(fe->cell_height));
    if ((cell->attr & CELL_UNDERLINE) != 0) {
        int line = fe->baseline + 1;

        if (line > fe->cell_height - 1) {
            line = fe->cell_height - 1;
        }
        XftDrawRect(fe->draw, &fe->colours[fe->colors.role_fg[cell->role]], x,
                    y + line,
                    conv_uint(fe->cell_width), 1);
    }
    if ((cell->ch == ' ' && cell->mark[0] == 0) || cell->ch == 0) {
        return;
    }

    if ((cell->ch & SCREEN_TAIL) != 0) {
        start -= fe->cell_width;
        width *= 2;
    } else if (char_width(code) == 2) {
        width *= 2;
    } else if (code != ' ') {
        target.fe = fe;
        target.x = x;
        target.y = y;
        target.fg = fe->colors.role_fg[cell->role];
        target.bg = fe->colors.role_bg[cell->role];
        if (box_draw(fill_rectangle, &target, code, fe->cell_width,
                     fe->cell_height) != 0) {
            return;
        }
    }
    draw_glyph(fe, cell, x, y, start, width);
}


/* Copy the part of the picture which is wanted (what changed and what was
 * exposed) to the window, in one request, and flush. */
static void
copy_picture(struct frontend *fe, struct damage *wanted)
{
    int x;
    int y;
    int width;
    int height;

    if (damage_take(wanted, &x, &y, &width, &height) == 0) {
        return;
    }
    if (x < 0) {
        width += x;
        x = 0;
    }
    if (y < 0) {
        height += y;
        y = 0;
    }
    if (x + width > fe->width) {
        width = fe->width - x;
    }
    if (y + height > fe->height) {
        height = fe->height - y;
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    XCopyArea(fe->display, fe->picture, fe->window,
              DefaultGC(fe->display, fe->screen_number), x, y,
              conv_uint(width), conv_uint(height), x, y);
    fe->stats.copies++;
    fe->stats.flushes++;
    XFlush(fe->display);
}


/* Keep the counters in the file named by LMSB_DRAW_STATS (a script reads
 * them while the program runs); nothing is written when they have not
 * changed since the last time. */
static void
write_stats(struct frontend *fe)
{
    FILE *stream;

    if (fe->stats_path == NULL ||
        memcmp(&fe->stats, &fe->stats_written, sizeof fe->stats) == 0) {
        return;
    }
    fe->stats_written = fe->stats;
    stream = fopen(fe->stats_path, "w");
    if (stream != NULL) {
        draw_stats_print(&fe->stats, stream);
        fclose(stream);
    }
}


/* Fill a rectangle of pixels of the picture (the painter of ctldraw.c). */
static void
paint_rect(void *context, int x, int y, int width, int height,
           const struct rgb *color)
{
    struct frontend *fe = context;
    XftColor mixed;
    XRenderColor rc;

    rc.red = conv_ushort(color->red * 257);
    rc.green = conv_ushort(color->green * 257);
    rc.blue = conv_ushort(color->blue * 257);
    rc.alpha = 0xffff;
    if (XftColorAllocValue(fe->display, fe->visual, fe->colormap, &rc,
                           &mixed)) {
        XftDrawRect(fe->draw, &mixed, x, y, conv_uint(width),
                    conv_uint(height));
        XftColorFree(fe->display, fe->visual, fe->colormap, &mixed);
    }
}


static int
same_control(const struct screen_control *a, const struct screen_control *b)
{
    return a->kind == b->kind && a->column == b->column && a->row == b->row &&
           a->width == b->width && a->height == b->height &&
           a->flags == b->flags && a->start == b->start &&
           a->length == b->length;
}


static int
has_control(const struct screen_control *list, int count,
            const struct screen_control *control)
{
    int i;

    for (i = 0; i < count; i++) {
        if (same_control(&list[i], control) != 0) {
            return 1;
        }
    }

    return 0;
}


/* Before the cells are drawn: the cells under a control which is new, has
 * changed, or lies over cells which will be drawn again, are forgotten, and
 * so are those under a control which is gone, so that the picture of the
 * control is replaced.  Returns the number of controls to paint afterwards
 * (their flags in "dirty"). */
static void
controls_prepare(struct frontend *fe, unsigned char *dirty)
{
    const struct screen *screen = fe->screen;
    int i;

    for (i = 0; i < fe->drawn_count; i++) {
        if (has_control(screen->controls, screen->control_count,
                        &fe->drawn[i]) == 0) {
            cell_cache_forget_area(&fe->cache, fe->drawn[i].column,
                                   fe->drawn[i].row, fe->drawn[i].width,
                                   fe->drawn[i].height);
        }
    }
    for (i = 0; i < screen->control_count; i++) {
        const struct screen_control *control = &screen->controls[i];

        dirty[i] = has_control(fe->drawn, fe->drawn_count, control) == 0 ||
                   cell_cache_area_differs(&fe->cache, screen, control->column,
                                           control->row, control->width,
                                           control->height) != 0;
        if (dirty[i] != 0) {
            cell_cache_forget_area(&fe->cache, control->column, control->row,
                                   control->width, control->height);
        }
    }
}


/* After the cells: paint the controls which were marked, and remember the
 * list. */
static void
controls_paint(struct frontend *fe, const unsigned char *dirty)
{
    const struct screen *screen = fe->screen;
    struct screen_control *copy;
    int i;

    for (i = 0; i < screen->control_count; i++) {
        const struct screen_control *control = &screen->controls[i];
        int x;
        int y;
        int width;
        int height;

        if (dirty[i] == 0) {
            continue;
        }
        ctldraw_control(paint_rect, fe, &fe->colors, screen, control,
                        fe->cell_width, fe->cell_height);
        ctldraw_bounds(control, fe->cell_width, fe->cell_height, &x, &y,
                       &width, &height);
        damage_add(&fe->exposed, x, y, width, height);
    }
    copy = realloc(fe->drawn, sizeof *copy *
                   (screen->control_count > 0 ? conv_size(screen->control_count)
                    : 1));
    if (copy == NULL) {
        fe->drawn_count = 0;

        return;
    }
    fe->drawn = copy;
    for (i = 0; i < screen->control_count; i++) {
        fe->drawn[i] = screen->controls[i];
    }
    fe->drawn_count = screen->control_count;
}


void
fe_refresh(struct frontend *fe)
{
    unsigned char *dirty = calloc(conv_size(fe->screen->control_count) + 1, 1);

    fe->stats.refreshes++;
    if (fe->epoch != colors_epoch()) {
        /* A role of the pool has another pair now: nothing which was drawn
         * can be trusted. */
        fe->epoch = colors_epoch();
        invalidate(fe);
    }
    if (dirty != NULL) {
        controls_prepare(fe, dirty);
    }
    fe->stats.cells_drawn += cell_cache_refresh(&fe->cache, fe->screen,
                                                draw_cell, fe,
                                                fe->cell_width,
                                                fe->cell_height,
                                                &fe->exposed);
    if (dirty != NULL) {
        controls_paint(fe, dirty);
        free(dirty);
    }
    copy_picture(fe, &fe->exposed);
    write_stats(fe);
}


static void
find_modifier_masks(struct frontend *fe)
{
    XModifierKeymap *map = XGetModifierMapping(fe->display);
    int bit;
    int slot;

    fe->alt_mask = Mod1Mask;
    fe->numlock_mask = Mod2Mask;
    for (bit = 3; bit < 8; bit++) {
        for (slot = 0; slot < map->max_keypermod; slot++) {
            KeyCode code = map->modifiermap[bit * map->max_keypermod + slot];
            KeySym sym;

            if (code == 0) {
                continue;
            }
            sym = XkbKeycodeToKeysym(fe->display, code, 0, 0);
            if (sym == XK_Alt_L || sym == XK_Alt_R || sym == XK_Meta_L ||
                sym == XK_Meta_R) {
                fe->alt_mask = 1u << bit;
            } else if (sym == XK_Num_Lock) {
                fe->numlock_mask = 1u << bit;
            }
        }
    }
    XFreeModifiermap(map);
}


static int
modifiers_of(const struct frontend *fe, unsigned int state)
{
    int mods = 0;

    if ((state & ShiftMask) != 0) {
        mods |= MOD_SHIFT;
    }
    if ((state & ControlMask) != 0) {
        mods |= MOD_CTRL;
    }
    if ((state & fe->alt_mask) != 0) {
        mods |= MOD_ALT;
    }

    return mods;
}


/* Nonzero for the keys which only change what other keys mean. */
static int
is_modifier_key(KeySym base)
{
    return (base >= XK_Shift_L && base <= XK_Hyper_R) ||
        base == XK_Num_Lock || base == XK_Scroll_Lock ||
        base == XK_Mode_switch || base == XK_ISO_Level3_Shift;
}


/* Returns zero if the key is one of which the core need not hear. */
static int
translate_key(struct frontend *fe, XKeyEvent *xkey, int pressed,
              struct event *event)
{
    KeyCode code = xkey->keycode & 0xffu;
    KeySym base = XkbKeycodeToKeysym(fe->display, code, 0, 0);
    KeySym looked_up = NoSymbol;
    Status status = 0;
    struct key_event *key = &event->key;
    int length = 0;

    if (is_modifier_key(base) != 0) {
        return 0;
    }

    event->type = EVENT_KEY;
    key->keycode = xkey->keycode;
    key->pressed = pressed;
    key->mods = modifiers_of(fe, xkey->state);
    key->numlock = (xkey->state & fe->numlock_mask) != 0;
    key->keypad = key_is_keypad(base);
    key->text[0] = '\0';

    if (pressed != 0 && fe->input_context != NULL) {
        length = Xutf8LookupString(fe->input_context, xkey, key->text,
                                   conv_int(sizeof key->text) - 1, &looked_up,
                                   &status);
        if (status != XLookupChars && status != XLookupBoth) {
            length = 0;
        }
    } else if (pressed != 0) {
        length = XLookupString(xkey, key->text, conv_int(sizeof key->text) - 1,
                               &looked_up, NULL);
    }
    if (length < 0) {
        length = 0;
    }
    key->text[length] = '\0';

    key_name(base, key->mods, key->numlock, key->text, key->name,
             sizeof key->name);

    return 1;
}


/* The number of the click: see mouse_click_count.  The times are the ones
 * which the X server stamps on the events. */
static void
note_click(struct frontend *fe, const XEvent *xe, struct mouse_event *mouse)
{
    mouse->clicks = mouse_click_count(&fe->clicks, conv_int(xe->xbutton.button),
                                      mouse->column, mouse->row,
                                      xe->xbutton.time,
                                      fe->double_click_ms);
}


/* Whether a button is held, by the state of a pointer event. */
static int
button_held(unsigned int state)
{
    return (state & (Button1Mask | Button2Mask | Button3Mask | Button4Mask |
                     Button5Mask)) != 0;
}


/* Make the event of a press, a release or a move.  Returns zero when there is
 * no event: the pointer moved with no button held but stayed in its cell. */
static int
translate_button(struct frontend *fe, XEvent *xe, struct event *event)
{
    struct mouse_event *mouse = &event->mouse;
    int x = xe->xbutton.x;
    int y = xe->xbutton.y;

    event->type = EVENT_MOUSE;
    mouse->column = x < 0 ? 0 : x / fe->cell_width;
    mouse->row = y < 0 ? 0 : y / fe->cell_height;
    if (mouse->column >= fe->screen->columns) {
        mouse->column = fe->screen->columns - 1;
    }
    if (mouse->row >= fe->screen->rows) {
        mouse->row = fe->screen->rows - 1;
    }
    mouse->mods = modifiers_of(fe, xe->xbutton.state);
    mouse->button = 0;
    if (xe->type == MotionNotify) {
        if (button_held(xe->xmotion.state) == 0) {
            if (mouse->column == fe->hover_column &&
                mouse->row == fe->hover_row) {
                return 0;
            }
            fe->hover_column = mouse->column;
            fe->hover_row = mouse->row;
            mouse->action = MOUSE_HOVER;
        } else {
            mouse->action = MOUSE_MOVE;
        }
    } else {
        mouse->action = xe->type == ButtonPress ? MOUSE_PRESS :
            MOUSE_RELEASE;
        mouse->button = conv_int(xe->xbutton.button);
    }
    mouse->clicks = 1;
    if (xe->type == ButtonPress) {
        note_click(fe, xe, mouse);
    }

    return 1;
}


/* ---- The selections ---- */

/* The selection of a request: 0 primary, 1 clipboard, -1 another. */
static int
which_selection(const struct frontend *fe, Atom selection)
{
    if (selection == XA_PRIMARY) {
        return MOUSE_PRIMARY;
    }
    if (selection == fe->atom_clipboard) {
        return MOUSE_CLIPBOARD;
    }

    return -1;
}


/* Answer a request for a selection which the program owns.  The targets are
 * TARGETS, UTF8_STRING, STRING and TEXT; the bytes go in one property (INCR
 * is not used, see MOUSE_SELECTION_MAX in mouse_text.h). */
static void
answer_request(struct frontend *fe, const XSelectionRequestEvent *request)
{
    XEvent reply;
    int which = which_selection(fe, request->selection);
    Atom property = request->property != None ? request->property :
        request->target;

    memset(&reply, 0, sizeof reply);
    reply.xselection.type = SelectionNotify;
    reply.xselection.display = request->display;
    reply.xselection.requestor = request->requestor;
    reply.xselection.selection = request->selection;
    reply.xselection.target = request->target;
    reply.xselection.time = request->time;
    reply.xselection.property = None;
    if (which >= 0 && fe->selection[which] != NULL) {
        if (request->target == fe->atom_targets) {
            Atom targets[4];
            unsigned char packed[sizeof targets];

            targets[0] = fe->atom_targets;
            targets[1] = fe->atom_utf8;
            targets[2] = XA_STRING;
            targets[3] = fe->atom_text;
            memcpy(packed, targets, sizeof packed);
            XChangeProperty(fe->display, request->requestor, property,
                            XA_ATOM, 32, PropModeReplace, packed, 4);
            reply.xselection.property = property;
        } else if (request->target == fe->atom_utf8 ||
                   request->target == XA_STRING ||
                   request->target == fe->atom_text) {
            XChangeProperty(fe->display, request->requestor, property,
                            request->target == fe->atom_utf8 ?
                            fe->atom_utf8 : XA_STRING, 8, PropModeReplace,
                            fe->selection[which],
                            conv_uint_to_int(fe->selection_length[which]));
            reply.xselection.property = property;
        }
    }
    XSendEvent(fe->display, request->requestor, False, NoEventMask, &reply);
    XFlush(fe->display);
}


static void
selection_forget(struct frontend *fe, int which)
{
    free(fe->selection[which]);
    fe->selection[which] = NULL;
    fe->selection_length[which] = 0;
}


void
fe_selection_own(struct frontend *fe, int which, const char *bytes,
                 size_t length)
{
    unsigned char *copy;
    Atom selection = which == MOUSE_PRIMARY ? XA_PRIMARY :
        fe->atom_clipboard;

    if (which < 0 || which > 1 || length == 0 ||
        length > MOUSE_SELECTION_MAX) {
        return;
    }
    copy = malloc(length);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, bytes, length);
    selection_forget(fe, which);
    fe->selection[which] = copy;
    fe->selection_length[which] = length;
    XSetSelectionOwner(fe->display, selection, fe->window, CurrentTime);
    XFlush(fe->display);
}


int
fe_selection_fetch(struct frontend *fe, int which, char **bytes,
                   size_t *length)
{
    Atom selection = which == MOUSE_PRIMARY ? XA_PRIMARY :
        fe->atom_clipboard;
    XEvent xe;
    int polls;
    int arrived = 0;
    Atom type;
    int format;
    unsigned long items;
    unsigned long after;
    unsigned char *data = NULL;
    char *copy;

    if (which < 0 || which > 1) {
        return 1;
    }
    if (fe->selection[which] != NULL) {
        copy = malloc(fe->selection_length[which]);
        if (copy == NULL) {
            return 1;
        }
        memcpy(copy, fe->selection[which], fe->selection_length[which]);
        *bytes = copy;
        *length = fe->selection_length[which];

        return 0;
    }
    if (XGetSelectionOwner(fe->display, selection) == None) {
        return 1;
    }
    XDeleteProperty(fe->display, fe->window, fe->atom_property);
    XConvertSelection(fe->display, selection, fe->atom_utf8,
                      fe->atom_property, fe->window, CurrentTime);
    XFlush(fe->display);
    for (polls = 0; polls < SELECTION_POLLS && arrived == 0; polls++) {
        struct pollfd wait_for;

        if (XCheckTypedWindowEvent(fe->display, fe->window, SelectionNotify,
                                   &xe) != 0) {
            arrived = 1;
            break;
        }
        wait_for.fd = ConnectionNumber(fe->display);
        wait_for.events = POLLIN;
        wait_for.revents = 0;
        if (poll(&wait_for, 1, SELECTION_POLL_MS) > 0) {
            polls--;
        }
    }
    if (arrived == 0 || xe.xselection.property == None) {
        return 1;
    }
    if (XGetWindowProperty(fe->display, fe->window, fe->atom_property, 0,
                           conv_long(MOUSE_SELECTION_MAX / 4 + 1), True,
                           AnyPropertyType, &type, &format, &items, &after,
                           &data) != Success || data == NULL) {
        return 1;
    }
    if (type == fe->atom_incr || format != 8 || after != 0 ||
        items > MOUSE_SELECTION_MAX) {
        XFree(data);

        return 1;
    }
    copy = malloc(items + 1);
    if (copy == NULL) {
        XFree(data);

        return 1;
    }
    memcpy(copy, data, items);
    XFree(data);
    *bytes = copy;
    *length = items;

    return 0;
}


void
fe_set_double_click_ms(struct frontend *fe, unsigned long milliseconds)
{
    fe->double_click_ms = milliseconds;
}


/* Handle an X event.  Returns nonzero if the core has to hear of it. */
static int
translate(struct frontend *fe, XEvent *xe, struct event *event)
{
    int which;

    switch (xe->type) {
    case KeyPress:
        return translate_key(fe, &xe->xkey, 1, event);
    case KeyRelease:
        return translate_key(fe, &xe->xkey, 0, event);
    case ButtonPress:
    case ButtonRelease:
    case MotionNotify:
        return translate_button(fe, xe, event);
    case SelectionRequest:
        answer_request(fe, &xe->xselectionrequest);

        return 0;
    case SelectionClear:
        which = which_selection(fe, xe->xselectionclear.selection);
        if (which >= 0) {
            selection_forget(fe, which);
        }
        if (which == MOUSE_CLIPBOARD) {
            event->type = EVENT_SELECTION_LOST;
            event->mouse.button = which;

            return 1;
        }

        return 0;
    case Expose:
        fe->stats.expose_events++;
        damage_add(&fe->exposed, xe->xexpose.x, xe->xexpose.y,
                   xe->xexpose.width, xe->xexpose.height);

        return 0;
    case ConfigureNotify:
        fe->stats.configure_events++;
        if (xe->xconfigure.width != fe->width ||
            xe->xconfigure.height != fe->height) {
            fe->width = xe->xconfigure.width;
            fe->height = xe->xconfigure.height;
            if (fit_screen(fe) == 0) {
                event->type = EVENT_RESIZE;

                return 1;
            }
        }

        return 0;
    case ClientMessage:
        if (xe->xclient.data.l[0] >= 0 &&
            conv_ulong(xe->xclient.data.l[0]) == fe->delete_atom) {
            event->type = EVENT_CLOSE;

            return 1;
        }

        return 0;
    default:
        return 0;
    }
}


int
fe_wait_event(struct frontend *fe, struct event *event, int timeout_ms)
{
    struct pollfd wait_for[1 + FE_WAIT_MAX];
    size_t i;

    wait_for[0].fd = ConnectionNumber(fe->display);
    wait_for[0].events = POLLIN;
    for (i = 0; i < fe->wait_count; i++) {
        wait_for[1 + i].fd = fe->wait_fds[i];
        wait_for[1 + i].events = POLLIN;
    }

    for (;;) {
        while (XPending(fe->display) > 0) {
            XEvent xe;

            XNextEvent(fe->display, &xe);
            if (XFilterEvent(&xe, None)) {
                continue;
            }
            if (translate(fe, &xe, event) != 0) {
                return 1;
            }
        }
        copy_picture(fe, &fe->exposed);
        write_stats(fe);
        if (timeout_ms == 0 ||
            poll(wait_for, 1 + fe->wait_count, timeout_ms) <= 0) {
            return 0;
        }
        if (wait_for[0].revents == 0) {
            /* Only the other descriptors have data. */
            return 0;
        }
    }
}


static int
use_font(struct frontend *fe, const char *family, double size)
{
    XftFont *font = open_family(fe, family, size);
    XftFont *old = fe->font;

    if (font == NULL) {
        return -1;
    }
    close_fallbacks(fe);
    if (fe->bold != NULL) {
        XftFontClose(fe->display, fe->bold);
    }
    fe->font = font;
    fe->bold = open_bold(fe, family, size);
    snprintf(fe->family, sizeof fe->family, "%s", family);
    fe->size = size;
    measure_font(fe);
    if (old != NULL) {
        XftFontClose(fe->display, old);
    }

    return 0;
}


void
fe_set_wait_fds(struct frontend *fe, const int *fds, size_t count)
{
    size_t i;

    fe->wait_count = count < FE_WAIT_MAX ? count : FE_WAIT_MAX;
    for (i = 0; i < fe->wait_count; i++) {
        fe->wait_fds[i] = fds[i];
    }
}


int
fe_set_font(struct frontend *fe, const char *family, double size)
{
    /* The family may be the name which the front end holds now. */
    char copy[sizeof fe->family];

    snprintf(copy, sizeof copy, "%s", family);
    if (use_font(fe, copy, size) != 0) {
        return -1;
    }
    set_size_hints(fe);
    if (fit_screen(fe) != 0) {
        return -1;
    }
    fe_refresh(fe);

    return 0;
}


const char *
fe_font_family(const struct frontend *fe)
{
    return fe->family;
}


double
fe_font_size(const struct frontend *fe)
{
    return fe->size;
}


void
fe_bell(struct frontend *fe)
{
    XBell(fe->display, 0);
    XFlush(fe->display);
}


struct screen *
fe_screen(struct frontend *fe)
{
    return fe->screen;
}


static void
free_colours(struct frontend *fe)
{
    int i;

    if (fe->colours_ready == 0) {
        return;
    }
    for (i = 0; i < TABLE_COUNT; i++) {
        XftColorFree(fe->display, fe->visual, fe->colormap, &fe->colours[i]);
    }
    fe->colours_ready = 0;
}


/* Use a color table, and the roles which name its entries. */
static void
allocate_colours(struct frontend *fe, const struct screen_colors *colors)
{
    const struct rgb *palette = colors->table;
    XRenderColor rc;
    int i;

    free_colours(fe);
    fe->colors = *colors;
    for (i = 0; i < TABLE_COUNT; i++) {
        fe->palette[i] = palette[i];
        rc.red = palette[i].red * 257;
        rc.green = palette[i].green * 257;
        rc.blue = palette[i].blue * 257;
        rc.alpha = 0xffff;
        XftColorAllocValue(fe->display, fe->visual, fe->colormap, &rc,
                           &fe->colours[i]);
    }
    fe->colours_ready = 1;
}


void
fe_set_colors(struct frontend *fe, const struct screen_colors *colors)
{
    allocate_colours(fe, colors);
    invalidate(fe);
    fe_refresh(fe);
}


static void
open_input(struct frontend *fe)
{
    fe->input_method = XOpenIM(fe->display, NULL, NULL, NULL);
    fe->input_context = NULL;
    if (fe->input_method != NULL) {
        fe->input_context = XCreateIC(fe->input_method, XNInputStyle,
                                      XIMPreeditNothing | XIMStatusNothing,
                                      XNClientWindow, fe->window,
                                      XNFocusWindow, fe->window, NULL);
    }
}


struct frontend *
fe_open(int columns, int rows, const char *const *families, double size)
{
    struct frontend *fe = calloc(1, sizeof *fe);
    XSetWindowAttributes attributes;
    XClassHint hint;
    char class_name[] = "Lmsb";
    char instance_name[] = "lmsb";
    Bool supported;
    const char *stats_file = getenv("LMSB_DRAW_STATS");
    int i;

    if (fe == NULL) {
        return NULL;
    }
    fe->display = XOpenDisplay(NULL);
    if (fe->display == NULL) {
        fprintf(stderr, "lmsb: cannot open the X display\n");
        free(fe);

        return NULL;
    }
    if (stats_file != NULL && stats_file[0] != '\0') {
        fe->stats_path = strdup(stats_file);
    }
    fe->screen_number = DefaultScreen(fe->display);
    fe->visual = DefaultVisual(fe->display, fe->screen_number);
    fe->colormap = DefaultColormap(fe->display, fe->screen_number);

    for (i = 0; families[i] != NULL && fe->font == NULL; i++) {
        use_font(fe, families[i], size);
    }
    if (fe->font == NULL) {
        fprintf(stderr, "lmsb: no usable font was found\n");
        XCloseDisplay(fe->display);
        free(fe->stats_path);
        free(fe);

        return NULL;
    }

    /* A size which does not fit the display is made smaller. */
    screen_fit_size(&columns, &rows, fe->cell_width, fe->cell_height,
                    DisplayWidth(fe->display, fe->screen_number),
                    DisplayHeight(fe->display, fe->screen_number),
                    MINIMUM_COLUMNS, MINIMUM_ROWS);
    fe->width = columns * fe->cell_width;
    fe->height = rows * fe->cell_height;
    attributes.background_pixmap = None;
    attributes.event_mask = KeyPressMask | KeyReleaseMask | ButtonPressMask |
        ButtonReleaseMask | PointerMotionMask | ExposureMask |
        StructureNotifyMask | FocusChangeMask;
    fe->window = XCreateWindow(fe->display, DefaultRootWindow(fe->display),
                               0, 0, conv_uint(fe->width),
                               conv_uint(fe->height), 0,
                               CopyFromParent, InputOutput, fe->visual,
                               CWBackPixmap | CWEventMask, &attributes);
    XStoreName(fe->display, fe->window, "lmsb");
    fe->double_click_ms = MOUSE_DOUBLE_DEFAULT_MS;
    fe->hover_column = -1;
    fe->hover_row = -1;
    fe->atom_clipboard = XInternAtom(fe->display, "CLIPBOARD", False);
    fe->atom_utf8 = XInternAtom(fe->display, "UTF8_STRING", False);
    fe->atom_targets = XInternAtom(fe->display, "TARGETS", False);
    fe->atom_text = XInternAtom(fe->display, "TEXT", False);
    fe->atom_property = XInternAtom(fe->display, "LMSB_SELECTION", False);
    fe->atom_incr = XInternAtom(fe->display, "INCR", False);
    hint.res_name = instance_name;
    hint.res_class = class_name;
    XSetClassHint(fe->display, fe->window, &hint);
    fe->delete_atom = XInternAtom(fe->display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(fe->display, fe->window, &fe->delete_atom, 1);
    XkbSetDetectableAutoRepeat(fe->display, True, &supported);
    set_size_hints(fe);
    find_modifier_masks(fe);
    open_input(fe);

    {
        const struct color_scheme *scheme = colors_active();
        struct screen_colors colors;

        colors.table = scheme->table;
        colors.role_fg = scheme->role_fg;
        colors.role_bg = scheme->role_bg;
        allocate_colours(fe, &colors);
        fe->epoch = colors_epoch();
    }
    fe->draw = XftDrawCreate(fe->display, fe->window, fe->visual,
                             fe->colormap);
    damage_clear(&fe->exposed);

    fe->screen = screen_new(columns, rows);
    if (fe->screen == NULL || fit_screen(fe) != 0) {
        fe_close(fe);

        return NULL;
    }
    XMapWindow(fe->display, fe->window);
    XFlush(fe->display);

    return fe;
}


void
fe_close(struct frontend *fe)
{
    if (fe->stats_path != NULL) {
        write_stats(fe);
        free(fe->stats_path);
    }
    if (fe->input_context != NULL) {
        XDestroyIC(fe->input_context);
    }
    if (fe->input_method != NULL) {
        XCloseIM(fe->input_method);
    }
    selection_forget(fe, MOUSE_PRIMARY);
    selection_forget(fe, MOUSE_CLIPBOARD);
    close_fallbacks(fe);
    if (fe->draw != NULL) {
        XftDrawDestroy(fe->draw);
    }
    free_colours(fe);
    if (fe->font != NULL) {
        XftFontClose(fe->display, fe->font);
    }
    if (fe->bold != NULL) {
        XftFontClose(fe->display, fe->bold);
    }
    screen_free(fe->screen);
    cell_cache_free(&fe->cache);
    free(fe->drawn);
    if (fe->picture != None) {
        XFreePixmap(fe->display, fe->picture);
    }
    XDestroyWindow(fe->display, fe->window);
    XCloseDisplay(fe->display);
    free(fe);
}


static int
compare_names(const void *a, const void *b)
{
    const char *const *left = a;
    const char *const *right = b;

    return strcasecmp(*left, *right);
}


int
fe_font_families(struct font_list *list, int all)
{
    FcPattern *pattern = FcPatternCreate();
    FcObjectSet *wanted = FcObjectSetBuild(FC_FAMILY, FC_SPACING,
                                           FC_CHARSET, NULL);
    FcFontSet *fonts = FcFontList(NULL, pattern, wanted);
    int i;
    int j;

    list->names = NULL;
    list->count = 0;
    FcPatternDestroy(pattern);
    FcObjectSetDestroy(wanted);
    if (fonts == NULL) {
        return -1;
    }

    list->names = calloc(conv_size(fonts->nfont + 1), sizeof *list->names);
    for (i = 0; list->names != NULL && i < fonts->nfont; i++) {
        FcChar8 *family = NULL;
        FcCharSet *charset = NULL;
        int spacing = FC_PROPORTIONAL;
        char name[128];
        int duplicate = 0;
        FcChar32 letter;
        int usable = 1;

        if (FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &family) !=
            FcResultMatch) {
            continue;
        }
        FcPatternGetInteger(fonts->fonts[i], FC_SPACING, 0, &spacing);
        if (all == 0 && spacing != FC_MONO && spacing != FC_CHARCELL) {
            continue;
        }

        /* Text needs the characters of ordinary text, which excludes the
         * fonts of emoji and of scripts without Latin letters. */
        if (FcPatternGetCharSet(fonts->fonts[i], FC_CHARSET, 0, &charset) ==
            FcResultMatch) {
            for (letter = ' '; letter <= '~'; letter++) {
                if (FcCharSetHasChar(charset, letter) == 0) {
                    usable = 0;
                }
            }
        }
        if (usable == 0) {
            continue;
        }
        snprintf(name, sizeof name, "%s", family);
        for (j = 0; j < list->count; j++) {
            if (strcasecmp(list->names[j], name) == 0) {
                duplicate = 1;
            }
        }
        if (duplicate == 0) {
            char *copy = strdup(name);

            if (copy != NULL) {
                list->names[list->count] = copy;
                list->count++;
            }
        }
    }
    FcFontSetDestroy(fonts);
    if (list->names == NULL) {
        return -1;
    }
    qsort(list->names, conv_size(list->count), sizeof *list->names,
          compare_names);

    return 0;
}


void
fe_free_font_list(struct font_list *list)
{
    int i;

    for (i = 0; i < list->count; i++) {
        free(list->names[i]);
    }
    free(list->names);
    list->names = NULL;
    list->count = 0;
}
