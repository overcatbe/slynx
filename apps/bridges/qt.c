/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Qt bridge: the theme's colours and fonts for Qt and KDE programs.
 *
 * Qt programs take their colours from the platform theme; KDE's (QT_QPA_PLATFORMTHEME=kde, which
 * slynx-session sets) reads them from ~/.config/kdeglobals: groups [Colors:Window], [Colors:View],
 * [Colors:Button], [Colors:Selection], [Colors:Tooltip], [Colors:Header], [Colors:Complementary],
 * each with BackgroundNormal, ForegroundNormal, DecorationFocus … as "r,g,b". We write those groups
 * and, in [General], the fonts and ColorScheme=slynx. Everything else in the file (a file dialog's
 * settings, other programs' groups) stays as it was; what we replace is kept and comes back at logout
 * (theirs.c, which knows the groups and keys too). Programs read it when they start. */
#include "bridges.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void rgb(const XftColor *c, char *out, size_t n)
{
    snprintf(out, n, "%d,%d,%d", c->color.red >> 8, c->color.green >> 8, c->color.blue >> 8);
}

/* one colour group: background, its alternate, text */
static void group(FILE *f, SxTheme *t, const char *name, const XftColor *bg, const XftColor *alt,
                  const XftColor *fg, const XftColor *fg_dim)
{
    char b[16], a[16], tx[16], dm[16], ac[16], fc[16], dg[16], ok[16];
    rgb(bg, b, sizeof b), rgb(alt, a, sizeof a), rgb(fg, tx, sizeof tx), rgb(fg_dim, dm, sizeof dm);
    rgb(&t->accent, ac, sizeof ac), rgb(&t->focus, fc, sizeof fc), rgb(&t->danger, dg, sizeof dg), rgb(&t->ok, ok, sizeof ok);
    fprintf(f, "[%s]\nBackgroundNormal=%s\nBackgroundAlternate=%s\nForegroundNormal=%s\nForegroundInactive=%s\n"
               "ForegroundActive=%s\nForegroundLink=%s\nForegroundVisited=%s\nForegroundNegative=%s\n"
               "ForegroundNeutral=%s\nForegroundPositive=%s\nDecorationFocus=%s\nDecorationHover=%s\n\n",
            name, b, a, tx, dm, ac, ac, fc, dg, ac, ok, fc, ac);
}

/* "Family,points,-1,5,weight,0,0,0,0,0": how Qt writes a font */
static void qt_font(const char *spec, char *out, size_t n)
{
    char family[128];
    int pt, bold;
    bridge_font(spec, family, sizeof family, &pt, &bold);
    snprintf(out, n, "%s,%d,-1,5,%d,0,0,0,0,0", family, pt, bold ? 75 : 50);
}

/* the same colours as a colour scheme of its own, ~/.local/share/color-schemes/slynx.colors: Krita,
 * Kdenlive and other KDE programs with their own theme menu list it as "slynx" (and kdeglobals'
 * ColorScheme=slynx names a file that exists) */
static int colour_scheme(SxApp *a)
{
    const char *dh = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    char dir[900], path[1000], tmp[1100];
    if (dh && *dh == '/')
        snprintf(dir, sizeof dir, "%s/color-schemes", dh);
    else
        snprintf(dir, sizeof dir, "%s/.local/share/color-schemes", h ? h : "");
    if (sx_mkdirs(dir, 0755) != 0)
        return 0;
    snprintf(path, sizeof path, "%s/slynx.colors", dir);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "we");
    if (!f)
        return 0;
    SxTheme *t = &a->theme;
    fprintf(f, "[General]\nColorScheme=slynx\nName=slynx\n\n");
    group(f, t, "Colors:Window", &t->bg, &t->surface, &t->fg, &t->dim);
    group(f, t, "Colors:View", &t->surface, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Button", &t->surface, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Selection", &t->accent, &t->accent, &t->accent_text, &t->accent_text);
    group(f, t, "Colors:Tooltip", &t->sidebar, &t->sidebar, &t->fg, &t->dim);
    group(f, t, "Colors:Header", &t->sidebar, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Complementary", &t->sidebar, &t->bg, &t->fg, &t->dim);
    if (fclose(f) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

int bridge_qt(SxApp *a)
{
    char path[1100], font[200], fixed[200], small[200], keys[1600], *groups = NULL;
    size_t n;
    bridge_config_path("kdeglobals", path, sizeof path);
    SxTheme *t = &a->theme;
    qt_font(sx_theme_get("font"), font, sizeof font);
    qt_font(sx_theme_get("font-mono"), fixed, sizeof fixed);
    qt_font(a->theme.font_small, small, sizeof small);  /* as worked out (font-small may be "auto") */
    snprintf(keys, sizeof keys,
             "ColorScheme=slynx\nfont=%s\nfixed=%s\nmenuFont=%s\ntoolBarFont=%s\nsmallestReadableFont=%s\n",
             font, fixed, font, font, small);
    FILE *f = open_memstream(&groups, &n);
    if (!f)
        return 0;
    fputc('\n', f);
    group(f, t, "Colors:Window", &t->bg, &t->surface, &t->fg, &t->dim);
    group(f, t, "Colors:View", &t->surface, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Button", &t->surface, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Selection", &t->accent, &t->accent, &t->accent_text, &t->accent_text);
    group(f, t, "Colors:Tooltip", &t->sidebar, &t->sidebar, &t->fg, &t->dim);
    group(f, t, "Colors:Header", &t->sidebar, &t->bg, &t->fg, &t->dim);
    group(f, t, "Colors:Complementary", &t->sidebar, &t->bg, &t->fg, &t->dim);
    fprintf(f, "[Icons]\nTheme=%s\n", bridge_icon_theme(a));
    int ok = fclose(f) == 0 && bridge_kdeglobals(path, keys, groups);
    free(groups);
    return colour_scheme(a) && ok;
}
