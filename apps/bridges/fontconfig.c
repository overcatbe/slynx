/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The fontconfig bridge: how text is drawn, for every program on every desktop.
 *
 * fontconfig is the library nearly every program asks which font to use and how to draw it
 * (GTK, Qt, Chromium, Firefox, LibreOffice, Electron, xterm's Xft fonts …). It reads the system's
 * rules in /etc/fonts first, then yours in ~/.config/fontconfig/conf.d/, which win. We write one
 * file there from the theme's font-antialias / font-hinting / font-subpixel:
 *
 *   ~/.config/fontconfig/conf.d/50-slynx.conf
 *
 * The rules work on the font that was found ("target font"), so they come last and win over the
 * system's rules and over what a program asked for. Programs read it when they start. It holds for
 * every session (XFCE too): fontconfig doesn't know which desktop runs. Deleting the file gives the
 * drawing back to the system. Which fonts are used is not touched. */
#include "bridges.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int pick(const char *v, const char *const *list, int n, int dflt)
{
    for (int i = 0; v && i < n; i++)
        if (!strcasecmp(v, list[i]))
            return i;
    return dflt;
}

/* mkdir -p, for the two folders under the config folder */
static int make_dirs(const char *path)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            if (mkdir(p, 0755) && errno != EEXIST)
                return 0;
            *s = '/';
        }
    return !mkdir(p, 0755) || errno == EEXIST;
}

int bridge_fontconfig(void)
{
    static const char *const HINTING[] = { "none", "slight", "medium", "full" };
    static const char *const STYLE[] = { "hintnone", "hintslight", "hintmedium", "hintfull" };
    static const char *const SUBPIXEL[] = { "none", "rgb", "bgr", "vrgb", "vbgr" };
    const char *aa = sx_theme_get("font-antialias");
    int smooth = !aa || strcasecmp(aa, "off") != 0;
    int hint = pick(sx_theme_get("font-hinting"), HINTING, 4, 1);
    int sub = pick(sx_theme_get("font-subpixel"), SUBPIXEL, 5, 0);

    char dir[1024], path[1100], tmp[1110];
    sx_config_path("fontconfig/conf.d", dir, sizeof dir);
    if (!make_dirs(dir))
        return 0;
    snprintf(path, sizeof path, "%s/50-slynx.conf", dir);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f,
            "<?xml version=\"1.0\"?>\n"
            "<!DOCTYPE fontconfig SYSTEM \"urn:fontconfig:fonts.dtd\">\n"
            "<!-- Written by slynx from ~/.config/slynx/theme (slynxsys: Desktop, Fonts).\n"
            "     Change it there: this file is written again on Apply and at login.\n"
            "     Delete it to give the drawing of text back to the system. -->\n"
            "<fontconfig>\n"
            "  <match target=\"font\">\n"
            "    <edit name=\"antialias\" mode=\"assign_replace\"><bool>%s</bool></edit>\n"
            "    <edit name=\"hinting\" mode=\"assign_replace\"><bool>%s</bool></edit>\n"
            "    <edit name=\"hintstyle\" mode=\"assign_replace\"><const>%s</const></edit>\n"
            "    <edit name=\"rgba\" mode=\"assign_replace\"><const>%s</const></edit>\n"
            "    <edit name=\"lcdfilter\" mode=\"assign_replace\"><const>lcddefault</const></edit>\n"
            "  </match>\n"
            "</fontconfig>\n",
            smooth ? "true" : "false", hint ? "true" : "false", STYLE[hint], SUBPIXEL[sub]);
    return fclose(f) == 0 && rename(tmp, path) == 0;
}
