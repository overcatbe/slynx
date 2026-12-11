/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Terminal themes: slynxterm's colours, apart from the desktop theme (switching or importing a
 * desktop theme never touches them). Background, text, the 16 colours programs ask for, selection
 * and cursor. One small file each, "key = value" lines as a theme:
 *
 *   <slynx data>/terminal-themes/<id>       the ones that come with slynx
 *   ~/.config/slynx/terminal-themes/<id>    yours: imported or saved
 *   ~/.config/slynx/terminal                the one in use (slynxsys writes it; a settings file, so
 *                                           every slynxterm hears when it changes)
 *
 * Keys: name, background, foreground, color0 … color15, selection, cursor. A value is #rrggbb or a
 * desktop theme colour: $background, $foreground, $danger, $ok, $dim, $harmony1 … 3 (the theme's
 * three harmony colours); that's how "Theme colours" follows the desktop theme. A bright colour
 * (color8 … 15) not given: its base colour (0 … 7) a little lighter, or darker on a light
 * background. Selection and cursor not given: drawn reversed, as always. Nothing chosen yet (no
 * ~/.config/slynx/terminal): "Theme colours" (terminal-themes/theme), so the terminal follows the
 * desktop theme until you pick one. */
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <sys/stat.h>

/* the 16 slynxterm always had */
static const uint32_t CLASSIC[16] = {
    0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
    0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
};

typedef const char *(*Getter)(const char *key, void *ctx);

static int hex_rgb(const char *v, uint32_t *out)
{
    unsigned x;
    if (!v || v[0] != '#' || strlen(v) < 7 || sscanf(v + 1, "%6x", &x) != 1)
        return 0;
    *out = x & 0xffffff;
    return 1;
}

/* #rrggbb, or $name: a desktop theme colour now ($harmony1 … 3: its harmony's) */
static int color_of(const char *v, uint32_t *out)
{
    if (!v)
        return 0;
    while (*v == ' ' || *v == '\t')
        v++;
    if (*v != '$')
        return hex_rgb(v, out);
    if (!strncmp(v + 1, "harmony", 7) && v[8] >= '1' && v[8] <= '3') {
        char h[3][8];
        sx_theme_harmony(h);
        return hex_rgb(h[v[8] - '1'], out);
    }
    return hex_rgb(sx_theme_get(v + 1), out);
}

static int is_light(uint32_t c)
{
    double l = 0.2126 * (c >> 16 & 0xff) + 0.7152 * (c >> 8 & 0xff) + 0.0722 * (c & 0xff);
    return l > 140;
}

/* a bright twin: a quarter of the way to white (on a light background: a fifth darker) */
static uint32_t twin(uint32_t c, int light)
{
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        unsigned v = c >> s & 0xff;
        v = light ? v * 4 / 5 : v + (255 - v) / 4;
        out |= (uint32_t) v << s;
    }
    return out;
}

/* WCAG relative luminance, and the contrast of two colours (1 … 21) */
static double lum(uint32_t c)
{
    double v[3];
    for (int i = 0; i < 3; i++) {
        double s = (c >> (16 - 8 * i) & 0xff) / 255.0;
        v[i] = s <= 0.03928 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static double contrast(uint32_t a, uint32_t b)
{
    double la = lum(a), lb = lum(b);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/* a colour taken from the desktop theme ($harmony1 …: made for buttons, not for text) made readable
 * on the background: lighter (darker on a light one) until its contrast is 4.5, as WCAG asks of
 * text. Colours written as #rrggbb (Solarized …) stay exactly as they are */
static uint32_t readable(uint32_t c, uint32_t bg, int light)
{
    for (int k = 0; k < 12 && contrast(c, bg) < 4.5; k++) {
        uint32_t o = 0;
        for (int s = 16; s >= 0; s -= 8) {
            unsigned v = c >> s & 0xff;
            v = light ? v * 7 / 8 : v + (255 - v) / 6 + 1;
            o |= (uint32_t) (v > 255 ? 255 : v) << s;
        }
        c = o;
    }
    return c;
}

static void fill(Getter get, void *ctx, SxTermColors *out)
{
    memset(out, 0, sizeof *out);
    /* nothing said: black and white (never the desktop theme's: terminal is terminal) */
    if (!color_of(get("background", ctx), &out->bg))
        out->bg = 0x000000;
    if (!color_of(get("foreground", ctx), &out->fg))
        out->fg = 0xffffff;
    int light = is_light(out->bg), given[16] = { 0 };
    for (int i = 0; i < 16; i++) {
        char key[16];
        snprintf(key, sizeof key, "color%d", i);
        const char *v = get(key, ctx);
        given[i] = color_of(v, &out->color[i]);
        while (v && (*v == ' ' || *v == '\t'))
            v++;
        if (given[i] && v[0] == '$' && i != 0 && i != 8)     /* black stays dark: it's the background's */
            out->color[i] = readable(out->color[i], out->bg, light);
    }
    for (int i = 0; i < 16; i++)
        if (!given[i])
            out->color[i] = i >= 8 && given[i - 8] ? twin(out->color[i - 8], light) : CLASSIC[i];
    out->has_sel = color_of(get("selection", ctx), &out->sel);
    out->has_cursor = color_of(get("cursor", ctx), &out->cursor);
    const char *n = get("name", ctx);
    snprintf(out->name, sizeof out->name, "%s", n ? n : "");
}

static const char *from_settings(const char *key, void *ctx)
{
    (void) ctx;
    return sx_setting_get("terminal", key);
}

void sx_term_colors(SxTermColors *out)
{
    if (!sx_term_chosen()) {            /* none chosen: Theme colours, following the desktop */
        char dir[1024], path[1100];
        sx_term_themes_dir(1, dir, sizeof dir);
        snprintf(path, sizeof path, "%s/" SX_TERM_DEFAULT, dir);
        if (sx_term_colors_file(path, out))
            return;
    }
    fill(from_settings, NULL, out);
}

/* a terminal theme was ever chosen (slynxsys → slynxterm writes its name, or colours) */
int sx_term_chosen(void)
{
    return sx_setting_get("terminal", "name") || sx_setting_get("terminal", "from") ||
           sx_setting_get("terminal", "background");
}

/* ---- colours not saved anywhere yet (slynxsys's page, live) ---- */
typedef struct {
    const char *const *keys, *const *values;
    int n;
} KV;

static const char *from_kv(const char *key, void *ctx)
{
    KV *kv = ctx;
    for (int i = 0; i < kv->n; i++)
        if (kv->keys[i] && !strcmp(kv->keys[i], key))
            return kv->values[i] && *kv->values[i] ? kv->values[i] : NULL;
    return NULL;
}

void sx_term_colors_kv(const char *const *keys, const char *const *values, int n, SxTermColors *out)
{
    KV kv = { keys, values, n };
    fill(from_kv, &kv, out);
}

/* ---- "Your own" from three colours (a harmony's) ---- */
static uint32_t mix(uint32_t a, uint32_t b, double t)
{
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        double v = (a >> s & 0xff) * (1 - t) + (b >> s & 0xff) * t;
        out |= (uint32_t) (v + 0.5) << s;
    }
    return out;
}

/* background and text from the first colour (very dark or very light, a hint of it); blue, magenta
 * and cyan the three; red and green the desktop theme's danger and ok (fixed meanings); yellow an
 * amber; black and white from the background and text; all readable; the bright ones derived */
void sx_term_from_harmony(const char colors[3][8], int light, SxTermColors *out)
{
    memset(out, 0, sizeof *out);
    uint32_t c[3];
    for (int i = 0; i < 3; i++)
        if (!hex_rgb(colors[i], &c[i]))
            c[i] = 0x5c9cf5;
    uint32_t bg = light ? mix(c[0], 0xffffff, 0.92) : mix(c[0], 0x000000, 0.86);
    uint32_t fg = light ? mix(c[0], 0x000000, 0.80) : mix(c[0], 0xffffff, 0.86);
    out->bg = bg, out->fg = fg;
    uint32_t danger = 0xe5534b, ok = 0x57ab5a;
    hex_rgb(sx_theme_get("danger"), &danger);
    hex_rgb(sx_theme_get("ok"), &ok);
    if (light) {                        /* on a light background "black" is the dark text, "white" a grey */
        out->color[0] = fg;
        out->color[7] = mix(fg, bg, 0.35);
        out->color[8] = mix(bg, fg, 0.55);
        out->color[15] = mix(fg, 0x000000, 0.3);
    } else {
        out->color[0] = mix(bg, fg, 0.15);
        out->color[7] = fg;
        out->color[8] = mix(bg, fg, 0.45);
        out->color[15] = mix(fg, 0xffffff, 0.5);
    }
    out->color[1] = readable(danger, bg, light);
    out->color[2] = readable(ok, bg, light);
    out->color[3] = readable(0xd4a23a, bg, light);
    for (int i = 0; i < 3; i++)
        out->color[4 + i] = readable(c[i], bg, light);
    for (int i = 1; i < 7; i++)
        out->color[8 + i] = twin(out->color[i], light);
}

/* ---- a terminal theme file ---- */
#define TT_MAX 40
typedef struct {
    char key[TT_MAX][32], val[TT_MAX][96];
    int n;
} TTFile;

static const char *from_file(const char *key, void *ctx)
{
    TTFile *f = ctx;
    for (int i = f->n - 1; i >= 0; i--)
        if (!strcmp(f->key[i], key))
            return f->val[i];
    return NULL;
}

static int read_file(const char *path, TTFile *f)
{
    FILE *in = fopen(path, "r");
    if (!in)
        return 0;
    char line[256];
    f->n = 0;
    while (f->n < TT_MAX && fgets(line, sizeof line, in)) {
        char k[32], v[96];
        if (line[0] == '#' || sscanf(line, " %31[a-z0-9-] = %95[^\n]", k, v) != 2)
            continue;
        for (size_t e = strlen(v); e && (v[e - 1] == ' ' || v[e - 1] == '\t' || v[e - 1] == '\r'); e--)
            v[e - 1] = 0;
        snprintf(f->key[f->n], sizeof f->key[0], "%s", k);
        snprintf(f->val[f->n], sizeof f->val[0], "%s", v);
        f->n++;
    }
    fclose(in);
    return 1;
}

int sx_term_colors_file(const char *path, SxTermColors *out)
{
    TTFile f;
    if (!read_file(path, &f))
        return 0;
    fill(from_file, &f, out);
    return 1;
}

/* the value as the file says it ($background stays $background): for copying a theme into use */
int sx_term_theme_value(const char *path, const char *key, char *out, size_t n)
{
    TTFile f;
    const char *v = read_file(path, &f) ? from_file(key, &f) : NULL;
    snprintf(out, n, "%s", v ? v : "");
    return v != NULL;
}

void sx_term_themes_dir(int system, char *out, size_t n)
{
    if (!system) {
        sx_config_path("slynx/terminal-themes", out, n);
        return;
    }
#ifdef SLYNX_DATADIR
    snprintf(out, n, "%s/terminal-themes", SLYNX_DATADIR);
#else
    snprintf(out, n, "/usr/local/share/slynx/terminal-themes");
#endif
#ifdef SLYNX_SOURCE_THEMES
    struct stat st;                     /* not installed (tried from the build folder): the source's */
    if (stat(out, &st) != 0 || !S_ISDIR(st.st_mode)) {
        snprintf(out, n, "%s", SLYNX_SOURCE_THEMES);    /* …/data/themes: its sibling */
        char *slash = strrchr(out, '/');
        if (slash)
            snprintf(slash, n - (size_t) (slash - out), "/terminal-themes");
    }
#endif
}
