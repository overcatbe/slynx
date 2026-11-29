/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Xft bridge: how text is drawn, for every X program.
 *
 * Xft (the X library most programs draw text with) reads its defaults from the X resource
 * database when a program starts: Xft.antialias, Xft.hinting, Xft.hintstyle, Xft.rgba. We put the
 * theme's values there with xrdb, X.Org's own tool for that database. Programs that are already
 * running keep what they read at their start. */
#include "bridges.h"
#include <signal.h>
#include <stdio.h>
#include <strings.h>

static int pick(const char *v, const char *const *list, int n, int dflt)
{
    for (int i = 0; v && i < n; i++)
        if (!strcasecmp(v, list[i]))
            return i;
    return dflt;
}

int bridge_xft(void)
{
    static const char *const HINTING[] = { "none", "slight", "medium", "full" };
    static const char *const STYLE[] = { "hintnone", "hintslight", "hintmedium", "hintfull" };
    static const char *const SUBPIXEL[] = { "none", "rgb", "bgr", "vrgb", "vbgr" };
    const char *aa = sx_theme_get("font-antialias");
    int hint = pick(sx_theme_get("font-hinting"), HINTING, 4, 1);
    int sub = pick(sx_theme_get("font-subpixel"), SUBPIXEL, 5, 0);
    /* -nocpp: our text is plain, no macros to run it through */
    char text[300];
    snprintf(text, sizeof text,
             "Xft.antialias: %d\nXft.hinting: %d\nXft.hintstyle: %s\nXft.rgba: %s\nXft.lcdfilter: lcddefault\n",
             !aa || strcasecmp(aa, "off") != 0, hint > 0, STYLE[hint], SUBPIXEL[sub]);
    return sx_run((char *const[]) { "xrdb", "-merge", "-nocpp", NULL }, text, NULL, SX_RUN_QUIET, NULL) == 0;
}
