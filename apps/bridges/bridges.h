/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Bridges: the one slynx theme, handed on to everything that isn't slynx.
 *
 * slynx has one control system: ~/.config/slynx/theme. Each other toolkit or kind of program gets
 * a small bridge that tells it what the theme says, in its own language. A toolkit changes or a
 * new one comes along: one bridge changes or is added, the rest stays as it is.
 *
 *   xft.c        Xft.* X resources: how text is drawn (smoothing, hinting, subpixel order),
 *                for every X program that draws text with Xft (Qt, Chromium, xterm's Xft fonts …)
 *   fontconfig.c the same in ~/.config/fontconfig/conf.d/50-slynx.conf: fontconfig's own rules,
 *                which every program obeys, over the system's rules in /etc/fonts
 *   gtk.c        the colours for GTK 3 and 4: named colours in gtk-3.0/gtk.css and gtk-4.0/gtk.css
 *   qt.c         the colours and fonts for Qt and KDE programs: ~/.config/kdeglobals
 *   xsettings.c  the live channel to GTK programs: theme, font, how text is drawn (slynx-wm runs it)
 *   theirs.c     what was in those files before comes back at logout: other desktops keep their look
 *   icons.c      slynx's icons with their colours written in, for GTK and Qt (gtk-icons = on)
 *
 * slynx-wm runs them all whenever a theme is saved (it hears _SLYNX_THEME), and at its start. */
#ifndef SLYNX_BRIDGES_H
#define SLYNX_BRIDGES_H
#include "slynx.h"

/* the theme's font-antialias / font-hinting / font-subpixel as Xft.* resources; 0 = xrdb failed */
int bridge_xft(void);

/* the same as ~/.config/fontconfig/conf.d/50-slynx.conf; 0 = couldn't write it */
int bridge_fontconfig(void);

int bridge_gtk(SxApp *a);                   /* gtk-3.0/gtk.css and gtk-4.0/gtk.css; 0 = couldn't write */
int bridge_qt(SxApp *a);                    /* ~/.config/kdeglobals + color-schemes/slynx.colors; 0 = couldn't write */
int bridge_icons(SxApp *a);                 /* the coloured copy of slynx's icons (or it goes); 0 = couldn't */
const char *bridge_icon_theme(SxApp *a);    /* the icon theme GTK and Qt get: slynx-colors, else slynx's own choice */
int bridge_xsettings_start(SxApp *a);       /* 0: another manager runs (or we couldn't) */
void bridge_xsettings_update(SxApp *a);     /* the theme changed: tell GTK programs */

/* every bridge at once, after the theme was saved */
void bridge_all(SxApp *a);

/* for the bridges (util.c) */
void bridge_hex(const XftColor *c, char out[8]);
void bridge_font(const char *spec, char *family, size_t n, int *pt, int *bold);
void bridge_config_path(const char *rel, char *out, size_t n);   /* ~/.config/rel, folders made */
int bridge_block(const char *path, const char *start, const char *end, const char *body);
#define BRIDGE_GTK_START "slynx theme: start"
#define BRIDGE_GTK_END "slynx theme: end"

/* other desktops' look (theirs.c): bridge_leave takes slynx's out of their files again (at logout; no X) */
void bridge_leave(void);
/* kdeglobals with our [General] keys and our groups in it; what was there is kept the first time; 1 written */
int bridge_kdeglobals(const char *path, const char *keys, const char *groups);
char *bridge_read(const char *path);        /* malloc'd; NULL: there's no such file */
int bridge_write(const char *path, const char *text, int gone);     /* gone: an empty text removes it; 1 done */

#endif
