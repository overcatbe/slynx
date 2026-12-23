/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The theme: variables, like CSS custom properties, in ~/.config/slynx/theme.
 *
 *   # anything after # is a comment
 *   yellow     = #d4ff02          # your own name, used below
 *   accent     = $yellow          # $name = the value of another variable
 *   focus      = $accent
 *   radius     = 3
 *   font       = sans-serif:size=11
 *
 * The built-in defaults come first, then your file; whatever your file sets wins. Values are
 * resolved only at the end, so a variable may be used before the line that sets it. Unknown
 * names are simply kept for $references, so newer theme files work in older slynx versions. */
#include "slynx.h"
#include <X11/extensions/Xrandr.h>
#include <math.h>
#include <errno.h>
#include <strings.h>
#include <fontconfig/fontconfig.h>
#include <X11/Xatom.h>
#include <time.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

/* the neutral defaults: dark, quiet, sharp. A theme file makes it yours. */
static const char *DEFAULTS[][2] = {
    /* colours, by what they're for */
    { "background", "#1d1f24" },        /* the window */
    { "surface", "#26282e" },           /* things on it: fields, cards, buttons */
    { "background-dark", "#16181c" },   /* sidebars, the editor */
    /* automatic: the whole palette worked out from one colour (slynxsys → Appearance) */
    { "theme-mode", "custom" },         /* custom: every colour as set; auto: from theme-base */
    { "theme-tone", "dark" },           /* dark or light */
    { "theme-base", "#5c9cf5" },        /* the one colour */
    { "theme-harmony", "complementary" },/* monochromatic, analogous, complementary, split-complementary, triadic, tetradic */
    { "theme-tint", "none" },           /* the greys: none (pure grey), or 1, 2, 3: a hint of that colour */
    { "theme-depth", "70" },            /* how far the desktop gradient goes towards black / white, 0 … 100 */
    { "theme-own", "" },                /* the colours set by hand ("background foreground …"): your colour,
                                         * the harmony and the tint leave them be; Dark ↔ Light starts over */
    { "theme-name", "" },
    { "theme-author", "" },             /* who made it, and one line about it: plain text, short */
    { "theme-about", "" },
    { "window-icons", "on" },                   /* a tiny icon left of each window's title */
    { "title-size", "normal" },                 /* the title bars: normal, bigger, biggest (text, buttons, icon) */
    { "icon-colors", "theme" },                 /* slynx's icons: theme (colour 1 → 2, made to stand out), or own:
                                                 * set by hand in Appearance → Edit (↺ there: the theme's again) */
    { "icon-color", "" },                       /* own: from (empty: the accent); the same twice: one colour */
    { "icon-color-to", "" },                    /* own: to (empty: the focus colour) */
    { "icon-theme", "auto" },                   /* auto: slynx's own; without them Breeze (Dark), Adwaita */
    { "icon-backup", "" },                      /* with slynx's own: where those it lacks come from (gtk: the GTK theme's) */
    { "icons-ours-only", "off" },               /* only slynx's own icons; letters where none yet */
    /* other toolkits: the GTK theme for GTK programs' shapes (empty: Adwaita, dark or light as the
     * window colour is); their colours come from this theme either way (apps/bridges/) */
    { "gtk-theme", "" },               /* what you call it (slynxsys keeps it in themes/ under this name) */
    { "desktop", "$background" },       /* the desktop behind all windows */
    { "desktop-mode", "color" },        /* color, or gradient: from desktop to desktop-to */
    { "desktop-to", "$background-dark" },       /* the gradient's other end */
    { "desktop-direction", "vertical" },/* vertical (top to bottom), horizontal (left to right), or an angle
                                         * in degrees (0 up, 90 right, 180 down; 160: a gentle diagonal) */
    { "desktop-mirror", "off" },        /* on: there and back, desktop → desktop-to → desktop */
    { "desktop-picture", "" },          /* a picture over it (PNG, JPEG, WebP), filling each screen; empty: none */
    { "desktop-picture-strength", "100" },  /* how strongly: 100 covers, less lets the colour through */
    { "desktop-picture-tint", "off" },      /* on: the picture only its shape, in a gradient accent → focus */
    { "foreground", "#e4e4e7" },        /* text */
    { "dim", "#8b8d96" },               /* quieter text */
    { "disabled", "#55575e" },
    { "accent", "#5c9cf5" },            /* selection, focus, the main button */
    { "accent-text", "auto" },          /* text on the accent: auto = dark or light, whichever reads */
    { "border", "#34363d" },
    { "focus", "$accent" },             /* the ring around what the keyboard is on */
    { "selection", "$accent" },         /* selected text in browsers and GTK programs */
    { "danger", "#e5534b" },            /* delete, shut down */
    { "ok", "#57ab5a" },
    /* type */
    { "font", "sans-serif:size=11" },
    { "font-heading", "sans-serif:size=14:weight=bold" },
    { "font-small", "auto" },
    { "font-fallback", "DejaVu Sans Mono" },    /* characters the fonts lack (✳, ⠋, arrows …) come from it */                   /* auto: the normal font, a bit smaller */
    { "font-mono", "monospace:size=11" },        /* the terminal's */
    /* how text is drawn, for every program (slynxsys hands it on as Xft.* resources) */
    { "font-antialias", "on" },                 /* smooth edges */
    { "font-hinting", "slight" },               /* none, slight, medium, full */
    { "font-subpixel", "none" },                /* none, rgb, bgr, vrgb, vbgr: the screen's pixel order */
    /* the terminal: black and white */
    /* shape and space, in pixels at scale 1 */
    { "radius", "3" },
    { "border-width", "1" },
    { "padding", "12" },                /* at LOOK_DPI, less on a monitor with fewer pixels per inch: dpi_gaps() */
    { "spacing", "8" },
    /* how much hover and pressed change a colour, in percent */
    { "hover", "8" },
    { "pressed", "16" },
    /* the 3D look, "bevel": how strong in percent, 0 = flat. Not in here: a theme without it gets it
     * from the older bevel-style / bevel-strength (legacy_bevel), else 0 */
    /* the compositor's effects, off unless the theme switches them on (they cost a little) */
    { "shadows", "off" },               /* soft shadows under windows */
    { "fades", "off" },                 /* windows fade in and out */
};

/* ---- the variables: a small list of name = value ---- */
#define MAX_VARS 128
static struct { char name[64], value[256]; } VARS[MAX_VARS];
static int N_VARS;

static void var_set(const char *name, const char *value)
{
    for (int i = 0; i < N_VARS; i++)
        if (!strcmp(VARS[i].name, name)) {
            snprintf(VARS[i].value, sizeof VARS[i].value, "%s", value);
            return;
        }
    if (N_VARS == MAX_VARS)
        return;
    snprintf(VARS[N_VARS].name, sizeof VARS[N_VARS].name, "%s", name);
    snprintf(VARS[N_VARS].value, sizeof VARS[N_VARS].value, "%s", value);
    N_VARS++;
}

/* the final value: $name is followed (a few steps deep, so a loop can't hang us) */
static const char *var_get(const char *name)
{
    for (int depth = 0; depth < 8; depth++) {
        const char *v = NULL;
        for (int i = 0; i < N_VARS && !v; i++)
            if (!strcmp(VARS[i].name, name))
                v = VARS[i].value;
        if (!v)
            return NULL;
        if (v[0] != '$')
            return v;
        name = v + 1;
    }
    fprintf(stderr, "slynx: theme: $%s goes round in circles\n", name);
    return NULL;
}

static char *theme_path(char *out, size_t n);

/* your fonts: not the theme's. They live in ~/.config/slynx/fonts and lie on top of every theme
 * (the theme file's own font lines, an older one's, count for nothing); the Fonts tab writes them */
static const char *const PERSONAL[] = {
    "font", "font-heading", "font-small", "font-fallback", "font-mono",
    "font-antialias", "font-hinting", "font-subpixel", "title-size",
};
#define N_PERSONAL (sizeof PERSONAL / sizeof PERSONAL[0])
static char FONTS[N_PERSONAL][256];     /* as the fonts file has them */
static int FONTS_SET[N_PERSONAL];

static int personal(const char *name)
{
    for (size_t i = 0; i < N_PERSONAL; i++)
        if (!strcmp(PERSONAL[i], name))
            return (int) i;
    return -1;
}

static char *fonts_path(char *out, size_t n)
{
    sx_config_path("slynx/fonts", out, n);
    return out;
}

static int write_fonts(void)
{
    char path[1024], tmp[1100];
    fonts_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.%d", path, (int) getpid());
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    for (size_t i = 0; i < N_PERSONAL; i++)
        if (FONTS_SET[i])
            fprintf(f, "%-14s = %s\n", PERSONAL[i], FONTS[i]);
    if (fclose(f) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* the theme a new user starts with: no theme file of your own yet, this one is read instead, and
 * the first Save writes it into yours with the change */
#define FIRST_THEME "mars"

static FILE *first_theme(void)
{
    char dir[1024], path[1100];
    sx_themes_system_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/" FIRST_THEME, dir);
    FILE *f = fopen(path, "r");
#ifdef SLYNX_SOURCE_THEMES
    if (!f)                             /* an older install without it: the source tree's */
        f = fopen(SLYNX_SOURCE_THEMES "/" FIRST_THEME, "r");
#endif
    return f;
}

/* name = value lines of a file into fn (a comment after the value starts at " #") */
static void each_line(FILE *f, void (*fn)(const char *name, const char *value))
{
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *l = sx_trim(line), *eq = strchr(l, '=');
        if (!*l || *l == '#' || !eq)
            continue;
        *eq = 0;
        char *value = sx_trim(eq + 1);
        /* a comment after the value starts at " #"; the value's own first "#" is a colour */
        for (char *p = value + 1; *p; p++)
            if (*p == '#' && isspace((unsigned char) p[-1])) {
                *p = 0;
                break;
            }
        fn(sx_trim(l), sx_trim(value));
    }
}

static int THEME_FONT[N_PERSONAL];      /* the theme file had a line for it (to move once) */
static void theme_line(const char *name, const char *value)
{
    int p = personal(name);
    if (p >= 0) {
        THEME_FONT[p] = 1;
        snprintf(FONTS[p], sizeof FONTS[p], "%s", value);
    }
    var_set(name, value);
}

static void fonts_line(const char *name, const char *value)
{
    int p = personal(name);
    if (p < 0)
        return;                         /* only fonts in there */
    FONTS_SET[p] = 1;
    snprintf(FONTS[p], sizeof FONTS[p], "%s", value);
    var_set(name, value);
}

/* the scale was the theme's until 0.5.0, now it's the screen's (~/.config/slynx/display). No such file yet: the one
 * your theme had goes into it, once (so nothing changes) */
static void move_scale(void)
{
    const char *v = var_get("scale");
    if (!v || (strcmp(v, "auto") && atof(v) <= 0))
        return;
    char p[1024];
    sx_config_path("slynx/display", p, sizeof p);
    FILE *f = fopen(p, "wx");           /* x: only when it isn't there */
    if (!f)
        return;
    fprintf(f, "# display's own settings (slynxsys writes this; how slynx looks is in theme)\nscale = %s\n", v);
    fclose(f);
}

static void read_file(void)
{
    memset(THEME_FONT, 0, sizeof THEME_FONT);
    memset(FONTS_SET, 0, sizeof FONTS_SET);
    char tp[1024];
    FILE *own = fopen(theme_path(tp, sizeof tp), "r"), *f = own ? own : errno == ENOENT ? first_theme() : NULL;
    if (f) {
        each_line(f, theme_line);
        fclose(f);
    }
    if (own)
        move_scale();
    char fp[1024];
    FILE *ff = fopen(fonts_path(fp, sizeof fp), "r");
    if (ff) {                           /* your fonts, over the theme's */
        each_line(ff, fonts_line);
        fclose(ff);
    } else if (errno == ENOENT && own) {
        /* no fonts file yet: the ones your theme had move into it, once (so nothing changes) */
        for (size_t i = 0; i < N_PERSONAL; i++)
            FONTS_SET[i] = THEME_FONT[i];
        write_fonts();
    }
}

/* ---- turning values into what widgets use ---- */
static void color(SxApp *app, XftColor *c, const char *name)
{
    const char *v = var_get(name);
    if (!v || !XftColorAllocName(app->dpy, app->visual, app->cmap, v, c)) {
        fprintf(stderr, "slynx: theme: %s = \"%s\" is not a colour, using grey\n", name, v ? v : "");
        XftColorAllocName(app->dpy, app->visual, app->cmap, "#808080", c);
    }
}

static int number(const char *name)
{
    const char *v = var_get(name);
    return v ? atoi(v) : 0;
}

/* themes from before the one slider: bevel-style flat (or none) = 0, soft or glow = bevel-strength */
static int legacy_bevel(void)
{
    const char *bs = var_get("bevel-style");
    return bs && (!strcmp(bs, "soft") || !strcmp(bs, "glow")) ? number("bevel-strength") : 0;
}

static void text(char *out, size_t n, const char *name)
{
    const char *v = var_get(name);
    snprintf(out, n, "%s", v ? v : "sans-serif");
}

/* perceived brightness, 0 … 1 */
static double luminance(const XftColor *c)
{
    return (0.299 * c->color.red + 0.587 * c->color.green + 0.114 * c->color.blue) / 65535.0;
}

/* what was changed with sx_theme_set since the file was read: what sx_theme_save writes */
static char CHANGED[MAX_VARS][64];
static int N_CHANGED;

/* font-small = auto: the normal font's family, about 85 % of its size (labels, hints) */
static void small_from(const char *normal, char *out, size_t n)
{
    snprintf(out, n, "sans-serif:size=9");
    FcPattern *p = FcNameParse((const FcChar8 *) normal);
    if (!p)
        return;
    FcChar8 *fam;
    double d;
    char family[260] = "sans-serif";
    if (FcPatternGetString(p, FC_FAMILY, 0, &fam) == FcResultMatch) {
        size_t k = 0;               /* characters that mean something in a name get a backslash */
        for (const char *s = (const char *) fam; *s && k + 2 < sizeof family; s++) {
            if (strchr("\\-:,", *s))
                family[k++] = '\\';
            family[k++] = *s;
        }
        family[k] = 0;
    }
    if (FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &d) == FcResultMatch)
        snprintf(out, n, "%s:pixelsize=%d", family, (int) (d * 0.85 + 0.5) < 8 ? 8 : (int) (d * 0.85 + 0.5));
    else if (FcPatternGetDouble(p, FC_SIZE, 0, &d) == FcResultMatch)
        snprintf(out, n, "%s:size=%d", family, (int) (d * 0.85 + 0.5) < 6 ? 6 : (int) (d * 0.85 + 0.5));
    else
        snprintf(out, n, "%s:size=9", family);
    FcPatternDestroy(p);
}

/* turn the variables into the theme struct */
static void apply(SxApp *app)
{
    SxTheme *t = &app->theme;
    color(app, &t->bg, "background");
    color(app, &t->surface, "surface");
    color(app, &t->sidebar, "background-dark");
    color(app, &t->fg, "foreground");
    color(app, &t->dim, "dim");
    color(app, &t->disabled, "disabled");
    color(app, &t->accent, "accent");
    color(app, &t->border, "border");
    color(app, &t->focus, "focus");
    color(app, &t->danger, "danger");
    color(app, &t->ok, "ok");
    const char *at = var_get("accent-text");
    if (!at || !strcmp(at, "auto")) {
        const char *pick = luminance(&t->accent) > 0.55 ? "#101014" : "#ffffff";
        XftColorAllocName(app->dpy, app->visual, app->cmap, pick, &t->accent_text);
    } else {
        color(app, &t->accent_text, "accent-text");
    }
    color(app, &t->selection, "selection");
    if (t->selection.pixel == t->accent.pixel)
        t->selection_text = t->accent_text;
    else
        XftColorAllocName(app->dpy, app->visual, app->cmap, luminance(&t->selection) > 0.55 ? "#101014" : "#ffffff",
                          &t->selection_text);

    text(t->font, sizeof t->font, "font");
    text(t->font_heading, sizeof t->font_heading, "font-heading");
    text(t->font_small, sizeof t->font_small, "font-small");
    if (!strcmp(t->font_small, "auto"))
        small_from(t->font, t->font_small, sizeof t->font_small);

    t->radius = number("radius");
    t->border_width = number("border-width");
    t->padding = number("padding");
    t->spacing = number("spacing");
    /* touch mode (slynxsys → Appearance → Touch): roomier for fingers.
     * Rows and buttons are the font plus twice the spacing everywhere, so twice the spacing makes
     * a row about 48 px, the size fingers hit; the padding grows by half. Same theme otherwise. */
    if (sx_setting_bool("touch", "mode", 0)) {
        t->spacing *= 2;
        t->padding += t->padding / 2;
    }
    t->hover = number("hover");
    t->pressed = number("pressed");
    t->bevel = var_get("bevel") ? number("bevel") : legacy_bevel();
    if (t->bevel < 0)
        t->bevel = 0;
    if (t->bevel > 60)
        t->bevel = 60;
    /* the scale is the screen's, not the theme's (slynxsys → Appearance → Screen, ~/.config/slynx/display): a
     * theme's own scale line is left alone */
    const char *sc = sx_setting_get("display", "scale");
    t->scale = sc && *sc && strcmp(sc, "auto") ? atof(sc) : 0;
}

/* the main monitor's pixels per inch, from the size it says it has (along the diagonal: turned or not is the same);
 * one that says none counts as an ordinary one, 96. Asked again with every sx_theme_load */
static double DPI;
static void read_dpi(SxApp *app)
{
    int ev, er, n = 0, k = 0;
    XRRMonitorInfo *m = XRRQueryExtension(app->dpy, &ev, &er) ? XRRGetMonitors(app->dpy, app->root, True, &n) : NULL;
    for (int i = 0; m && i < n; i++)
        if (m[i].primary)
            k = i;
    DPI = 96;
    if (m && n > 0 && m[k].mwidth > 0 && m[k].mheight > 0)
        DPI = hypot(m[k].width, m[k].height) * 25.4 / hypot(m[k].mwidth, m[k].mheight);
    if (m)
        XRRFreeMonitors(m);
}

/* a size made for LOOK_DPI (the panel slynx was drawn on) on this monitor: the same to the eye, never more than px */
#define LOOK_DPI 215
int sx_dpi_size(SxApp *app, int px)
{
    if (DPI <= 0)
        read_dpi(app);
    return DPI >= LOOK_DPI ? px : (int) lround(px * DPI / LOOK_DPI);
}

/* padding and spacing for this monitor; the theme's own numbers are read after, so they win */
static void dpi_gaps(SxApp *app)
{
    static const struct { const char *name; int least; } GAPS[] = { { "padding", 5 }, { "spacing", 3 } };
    for (size_t i = 0; i < sizeof GAPS / sizeof GAPS[0]; i++) {
        int px = sx_dpi_size(app, number(GAPS[i].name));
        char v[16];
        snprintf(v, sizeof v, "%d", px > GAPS[i].least ? px : GAPS[i].least);
        var_set(GAPS[i].name, v);
    }
}

void sx_theme_load(SxApp *app)
{
    N_VARS = 0;
    N_CHANGED = 0;
    for (size_t i = 0; i < sizeof DEFAULTS / sizeof DEFAULTS[0]; i++)
        var_set(DEFAULTS[i][0], DEFAULTS[i][1]);
    read_dpi(app);
    dpi_gaps(app);
    read_file();
    if (!var_get("bevel")) {            /* an older theme: its 3D look as the one number */
        char v[16];
        snprintf(v, sizeof v, "%d", legacy_bevel());
        var_set("bevel", v);
    }
    apply(app);
}

void sx_app_apply_theme(SxApp *app);    /* app.c: scale, fonts, redraw everything */

/* change one variable now; every window follows at once. Saved only by sx_theme_save. */
/* a variable, not shown yet: for several at once (a palette), then sx_theme_apply_now once */
/* a theme's words (who made it, a line about it): text only, one line, at most max characters;
 * no # (it would start a comment) */
void sx_theme_words(char *s, int max)
{
    char *o = s;
    int chars = 0;
    for (const char *p = s; *p; p++) {
        unsigned char ch = (unsigned char) *p;
        if (ch == '#')
            continue;
        if (ch < 0x20 || ch == 0x7f)
            ch = ' ';
        if ((ch & 0xc0) != 0x80 && chars++ == max)  /* a character starts: one too many */
            break;
        if (ch == ' ' && (o == s || o[-1] == ' '))
            continue;
        *o++ = (char) ch;
    }
    while (o > s && o[-1] == ' ')
        o--;
    *o = 0;
}

static int words_max(const char *name)
{
    return !strcmp(name, "theme-author") ? SX_THEME_AUTHOR_MAX : !strcmp(name, "theme-about") ? SX_THEME_ABOUT_MAX : 0;
}

void sx_theme_put(const char *name, const char *value)
{
    char words[512];
    if (words_max(name) && value) {
        snprintf(words, sizeof words, "%s", value);
        sx_theme_words(words, words_max(name));
        value = words;
    }
    var_set(name, value);
    int known = 0;
    for (int i = 0; i < N_CHANGED; i++)
        known |= !strcmp(CHANGED[i], name);
    if (!known && N_CHANGED < MAX_VARS)
        snprintf(CHANGED[N_CHANGED++], sizeof CHANGED[0], "%s", name);
}

void sx_theme_apply_now(SxApp *app)
{
    apply(app);
    sx_app_apply_theme(app);
}

void sx_theme_set(SxApp *app, const char *name, const char *value)
{
    sx_theme_put(name, value);
    sx_theme_apply_now(app);
}

void sx_theme_reload(SxApp *app)
{
    sx_theme_load(app);
    sx_app_apply_theme(app);
}

/* every folder of dir that isn't there yet (mkdir -p); 0 when it's there now */
int sx_mkdirs(const char *dir, int mode)
{
    char p[4096];
    snprintf(p, sizeof p, "%s", dir);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, (mode_t) mode);
            *s = '/';
        }
    return mkdir(p, (mode_t) mode) == 0 || errno == EEXIST ? 0 : -1;
}

/* An ending put on a name that came without it ("story" → "story.epub"). millerSX asked about the name
 * as it was typed; the longer one may be there too, and nobody asked about that: "story (2).epub" then */
void sx_add_ending(char *path, size_t n, const char *end)
{
    char base[4096];
    struct stat st;
    snprintf(base, sizeof base, "%s", path);
    snprintf(path, n, "%s%s", base, end);
    for (int k = 2; k < 10000 && lstat(path, &st) == 0; k++)
        snprintf(path, n, "%s (%d)%s", base, k, end);
}

/* the folders a file will be in */
int sx_mkdirs_for(const char *file, int mode)
{
    char d[4096];
    snprintf(d, sizeof d, "%s", file);
    char *slash = strrchr(d, '/');
    if (!slash || slash == d)
        return 0;
    *slash = 0;
    return sx_mkdirs(d, mode);
}

/* a theme variable as on/off: on, yes, true, 1 are on; off, no, false, 0 are off; anything else
 * (or none) is dflt. The one place that says what "on" is, for every program */
int sx_theme_bool(const char *name, int dflt)
{
    const char *v = sx_theme_get(name);
    if (!v)
        return dflt;
    if (!strcasecmp(v, "on") || !strcasecmp(v, "yes") || !strcasecmp(v, "true") || !strcmp(v, "1"))
        return 1;
    if (!strcasecmp(v, "off") || !strcasecmp(v, "no") || !strcasecmp(v, "false") || !strcmp(v, "0"))
        return 0;
    return dflt;
}

/* a file in your config folder: $XDG_CONFIG_HOME, else ~/.config (every slynx program asks here,
 * so none puts a file somewhere else): sx_config_path("slynx/bar", …) */
void sx_config_path(const char *rel, char *out, size_t n)
{
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg)
        snprintf(out, n, "%s/%s", xdg, rel);
    else
        snprintf(out, n, "%s/.config/%s", home && *home ? home : "/tmp", rel);
}

static char *theme_path(char *out, size_t n)
{
    sx_config_path("slynx/theme", out, n);
    return out;
}

/* Write the changed variables into the theme file: a line that sets one is replaced in place
 * (its comment kept), the others are added at the end. Everything else in the file stays as you
 * wrote it. */
int sx_theme_save(SxApp *app)
{
    (void) app;
    char path[1024], tmp[1100];
    theme_path(path, sizeof path);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        mkdir(dir, 0755);           /* ~/.config/slynx, if it isn't there yet */
    }
    int done[MAX_VARS] = { 0 };
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *out = fopen(tmp, "w");
    if (!out)
        return 0;
    /* yours; none yet: the first theme's lines (not its comments), and from now on it's yours */
    FILE *in = fopen(path, "r");
    int from_first = 0;
    if (!in && errno == ENOENT && (in = first_theme()))
        from_first = 1;
    char line[512];
    while (in && fgets(line, sizeof line, in)) {
        char probe[512];
        snprintf(probe, sizeof probe, "%s", line);
        if (from_first && *sx_trim(probe) == '#')
            continue;
        char copy[512], *l, *eq;
        snprintf(copy, sizeof copy, "%s", line);
        l = sx_trim(copy);
        eq = strchr(l, '=');
        int replaced = 0;
        if (*l && *l != '#' && eq) {
            *eq = 0;
            char *name = sx_trim(l);
            if (personal(name) >= 0)
                continue;               /* fonts: yours, in the fonts file */
            if (!strcmp(name, "scale"))
                continue;               /* the scale: the screen's (~/.config/slynx/display), never a theme's */
            for (int i = 0; i < N_CHANGED; i++)
                if (!strcmp(CHANGED[i], name)) {
                    /* keep a comment at the end of the line */
                    char *value = sx_trim(eq + 1), *comment = NULL;
                    for (char *p = value + 1; *p; p++)
                        if (*p == '#' && isspace((unsigned char) p[-1])) {
                            comment = p;
                            break;
                        }
                    const char *v = NULL;
                    for (int k = 0; k < N_VARS; k++)
                        if (!strcmp(VARS[k].name, name))
                            v = VARS[k].value;
                    fprintf(out, "%-11s = %s%s%s\n", name, v ? v : "", comment ? "   " : "", comment ? comment : "");
                    done[i] = replaced = 1;
                    break;
                }
        }
        if (!replaced)
            fputs(line, out);
    }
    if (in)
        fclose(in);
    int fonts = 0;
    for (int i = 0; i < N_CHANGED; i++)
        if (!done[i]) {
            int p = personal(CHANGED[i]);
            if (p >= 0) {                   /* a font changed: into the fonts file */
                const char *fv = var_get(CHANGED[i]);
                snprintf(FONTS[p], sizeof FONTS[p], "%s", fv ? fv : "");
                FONTS_SET[p] = fonts = 1;
                continue;
            }
            const char *v = NULL;
            for (int k = 0; k < N_VARS; k++)
                if (!strcmp(VARS[k].name, CHANGED[i]))
                    v = VARS[k].value;
            fprintf(out, "%-11s = %s\n", CHANGED[i], v ? v : "");
        }
    int ok = fclose(out) == 0 && rename(tmp, path) == 0;
    if (ok && fonts)
        ok = write_fonts();
    if (ok) {
        N_CHANGED = 0;
        sx_theme_announce(app);
    }
    return ok;
}

/* ---- a saved theme, for every slynx program at once ----
 * The one who saved sets _SLYNX_THEME on the root window (a number that goes up); every slynx
 * program watches the root window and reads the theme file again when it changes. Plain X11:
 * no files to watch, works on every system X runs on. */
Atom sx_theme_atom(SxApp *app)
{
    static Atom a;
    if (!a)
        a = XInternAtom(app->dpy, "_SLYNX_THEME", False);
    return a;
}

void sx_theme_announce(SxApp *app)
{
    static long n;
    long v = (long) time(NULL) * 1000 + (++n % 1000);
    XChangeProperty(app->dpy, app->root, sx_theme_atom(app), XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &v, 1);
    XFlush(app->dpy);
}

int sx_theme_event(SxApp *app, const XEvent *ev)
{
    return ev->type == PropertyNotify && ev->xproperty.window == app->root &&
           ev->xproperty.atom == sx_theme_atom(app) && ev->xproperty.state == PropertyNewValue;
}

/* a colour moved toward another by pct percent: how hover and pressed are made */
void sx_color_mix(SxApp *app, const XftColor *a, const XftColor *b, int pct, XftColor *out)
{
    XRenderColor c = {
        .red = (unsigned short) (a->color.red + (b->color.red - a->color.red) * pct / 100),
        .green = (unsigned short) (a->color.green + (b->color.green - a->color.green) * pct / 100),
        .blue = (unsigned short) (a->color.blue + (b->color.blue - a->color.blue) * pct / 100),
        .alpha = 0xffff,
    };
    XftColorAllocValue(app->dpy, app->visual, app->cmap, &c, out);
}

/* the value of any variable, also your own ones; NULL if there's no such name */
const char *sx_theme_get(const char *name)
{
    return var_get(name);
}

/* what the file (or the defaults) says, before following $names: "$yellow", "#813d9c" */
const char *sx_theme_get_raw(const char *name)
{
    for (int i = 0; i < N_VARS; i++)
        if (!strcmp(VARS[i].name, name))
            return VARS[i].value;
    return NULL;
}

/* ---- theme files besides the one in use: saved themes ----
 * ~/.config/slynx/themes/<name>, the same format as the theme file. Read one to show it (a
 * preview), or make it the one in use. */
#define FILE_VARS 160
struct SxThemeFile {
    char name[FILE_VARS][64], value[FILE_VARS][256];
    int n;
};

SxThemeFile *sx_theme_file_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    SxThemeFile *tf = calloc(1, sizeof *tf);
    char line[512];
    while (fgets(line, sizeof line, f) && tf->n < FILE_VARS) {
        char *l = sx_trim(line), *eq = strchr(l, '=');
        if (!*l || *l == '#' || !eq)
            continue;
        *eq = 0;
        char *value = sx_trim(eq + 1);
        for (char *p = value + 1; *p; p++)
            if (*p == '#' && isspace((unsigned char) p[-1])) {
                *p = 0;
                break;
            }
        snprintf(tf->name[tf->n], sizeof tf->name[0], "%s", !strcmp(sx_trim(l), "sidebar") ? "background-dark" : sx_trim(l));   /* the old name */
        snprintf(tf->value[tf->n], sizeof tf->value[0], "%s", sx_trim(value));
        tf->n++;
    }
    fclose(f);
    return tf;
}

/* a variable's final value: the file's, following $names, else the default */
const char *sx_theme_file_get(SxThemeFile *tf, const char *name)
{
    for (int depth = 0; depth < 8; depth++) {
        const char *v = NULL;
        for (int i = tf->n - 1; i >= 0 && !v; i--)          /* the last line that sets it */
            if (!strcmp(tf->name[i], name))
                v = tf->value[i];
        for (size_t i = 0; i < sizeof DEFAULTS / sizeof DEFAULTS[0] && !v; i++)
            if (!strcmp(DEFAULTS[i][0], name))
                v = DEFAULTS[i][1];
        if (!v)
            return NULL;
        if (v[0] != '$')
            return v;                   /* its own line's (kept as long as tf) or the default: each
                                         * value its own, not one buffer the next call overwrote (the
                                         * gallery lost its wallpapers that way) */
        name = v + 1;
    }
    return NULL;
}

void sx_theme_file_free(SxThemeFile *tf)
{
    free(tf);
}

/* slynx's one wallpapers folder: installed with it, <datadir>/slynx/wallpapers (slynx.svg) */
void sx_wallpapers_dir(char *out, size_t n)
{
#ifdef SLYNX_DATADIR
    snprintf(out, n, "%s/wallpapers", SLYNX_DATADIR);
#else
    snprintf(out, n, "/usr/local/share/slynx/wallpapers");
#endif
}

/* your half of the wallpapers: $XDG_DATA_HOME/slynx/wallpapers (~/.local/share/…): the pictures
 * imported themes brought, named after their theme. slynx's own half is root's (installed) */
void sx_user_wallpapers_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/wallpapers", x);
    else
        snprintf(out, n, "%s/.local/share/slynx/wallpapers", h ? h : "");
}

/* a desktop-picture as a file: a path stays as it is; a name only ("slynx.svg": a theme can't know
 * where slynx is installed) is in your wallpapers folder, else in slynx's; "" none */
void sx_wallpaper_path(const char *value, char *out, size_t n)
{
    out[0] = 0;
    if (!value || !*value)
        return;
    if (strchr(value, '/')) {
        snprintf(out, n, "%s", value);
        return;
    }
    char dir[1024];
    sx_user_wallpapers_dir(dir, sizeof dir);
    snprintf(out, n, "%s/%s", dir, value);
    if (access(out, F_OK) == 0)
        return;
    sx_wallpapers_dir(dir, sizeof dir);
    snprintf(out, n, "%s/%s", dir, value);
}

/* how a theme names a picture: by its name when it lies in one of the wallpapers folders, else its
 * path */
void sx_wallpaper_value(const char *path, char *out, size_t n)
{
    char dir[2][1024];
    sx_user_wallpapers_dir(dir[0], sizeof dir[0]);
    sx_wallpapers_dir(dir[1], sizeof dir[1]);
    for (int i = 0; i < 2; i++) {
        size_t l = strlen(dir[i]);
        if (!strncmp(path, dir[i], l) && path[l] == '/' && !strchr(path + l + 1, '/')) {
            snprintf(out, n, "%s", path + l + 1);
            return;
        }
    }
    snprintf(out, n, "%s", path);
}

/* the themes that come with slynx (installed with it); not installed (tried from the build
 * folder, README "Try it without installing"): the ones in the source tree it was built from */
void sx_themes_system_dir(char *out, size_t n)
{
#ifdef SLYNX_DATADIR
    snprintf(out, n, "%s/themes", SLYNX_DATADIR);
#else
    snprintf(out, n, "/usr/local/share/slynx/themes");
#endif
#ifdef SLYNX_SOURCE_THEMES
    struct stat st;
    if (stat(out, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(out, n, "%s", SLYNX_SOURCE_THEMES);
#endif
}

void sx_themes_dir(char *out, size_t n)
{
    sx_config_path("slynx/themes", out, n);
}

/* a theme file written clean: a text file with data and a name. No comments, none at the
 * line ends either; your own colour names (a word, no -) only while a colour uses them; one
 * "name = value" a line. The one in use passed on its comments to every theme made from it */
static int is_default_name(const char *k)
{
    for (size_t i = 0; i < sizeof DEFAULTS / sizeof DEFAULTS[0]; i++)
        if (!strcmp(DEFAULTS[i][0], k))
            return 1;
    return 0;
}

int sx_theme_write_clean(const char *from, const char *to)
{
    FILE *in = fopen(from, "r");
    if (!in)
        return 0;
    enum { MAX_LINES = 256 };
    static char key[MAX_LINES][64], val[MAX_LINES][256];
    int n = 0;
    char line[512];
    while (n < MAX_LINES && fgets(line, sizeof line, in)) {
        char *l = sx_trim(line), *eq = strchr(l, '=');
        if (!*l || *l == '#' || !eq)
            continue;
        *eq = 0;
        char *k = sx_trim(l), *v = sx_trim(eq + 1);
        for (char *q = v + 1; *v && *q; q++)        /* a comment at the end; a colour's # starts it */
            if (*q == '#' && isspace((unsigned char) q[-1])) {
                *q = 0;
                v = sx_trim(v);
                break;
            }
        if (!*k || !sx_fits(key[n], "%s", k) || !sx_fits(val[n], "%s", v))
            continue;
        if (words_max(k))
            sx_theme_words(val[n], words_max(k));
        if (!strcmp(k, "desktop-direction")) {     /* the old words as the angle they meant */
            if (!strcmp(val[n], "vertical"))
                snprintf(val[n], sizeof val[n], "180");
            else if (!strcmp(val[n], "horizontal"))
                snprintf(val[n], sizeof val[n], "90");
        }
        n++;
    }
    fclose(in);
    char tmp[1300];
    if (!sx_fits(tmp, "%s.new", to))
        return 0;
    FILE *out = fopen(tmp, "w");
    if (!out)
        return 0;
    for (int i = 0; i < n; i++) {
        if (!strncmp(key[i], "terminal-", 9) || personal(key[i]) >= 0 || !strcmp(key[i], "scale"))
            continue;                           /* the terminal's own (term), your fonts (fonts), the screen's scale */
        if (!strchr(key[i], '-') && !is_default_name(key[i]) && val[i][0] == '#') {
            int used = 0;                           /* one of your own names: does a colour use it ($name)? */
            for (int j = 0; j < n && !used; j++)
                used = j != i && val[j][0] == '$' && !strcmp(val[j] + 1, key[i]);
            if (!used)
                continue;
        }
        fprintf(out, "%-11s = %s\n", key[i], val[i]);
    }
    static const char *const WORDS[] = { "theme-author", "theme-about" };
    for (int w = 0; w < 2; w++) {               /* always there, empty when nobody said */
        int has = 0;
        for (int i = 0; i < n && !has; i++)
            has = !strcmp(key[i], WORDS[w]);
        if (!has)
            fprintf(out, "%s = \n", WORDS[w]);
    }
    return fclose(out) == 0 && rename(tmp, to) == 0;
}

/* a theme's file name: its name with _ for the spaces ("Cobalt Dawn" → Cobalt_Dawn); the name
 * itself keeps them (theme-name) */
void sx_theme_file_name(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s", name);
    for (char *p = out; *p; p++)
        if (*p == ' ')
            *p = '_';
}

/* the theme in use, kept under a name, clean (save first) */
int sx_theme_save_as(const char *name)
{
    char dir[1024], path[1200], cur[1024];
    sx_themes_dir(dir, sizeof dir);
    char parent[1024];
    snprintf(parent, sizeof parent, "%s", dir);
    char *slash = strrchr(parent, '/');
    if (slash) {
        *slash = 0;
        mkdir(parent, 0755);
    }
    mkdir(dir, 0755);
    char file[256];
    sx_theme_file_name(name, file, sizeof file);
    if (!sx_fits(path, "%s/%s", dir, file))
        return 0;
    return sx_theme_write_clean(theme_path(cur, sizeof cur), path);
}

/* a saved theme becomes the one in use; every slynx program follows at once */

/* your fonts stay: they're not in the theme (~/.config/slynx/fonts) */
int sx_theme_use_file(SxApp *app, const char *path)
{
    char cur[1024];
    if (!sx_theme_write_clean(path, theme_path(cur, sizeof cur)))
        return 0;
    sx_theme_reload(app);
    sx_theme_announce(app);
    return 1;
}
