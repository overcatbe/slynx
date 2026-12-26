/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* XSETTINGS: settings GTK programs follow live, without starting again (the freedesktop.org
 * XSETTINGS specification). slynx-wm runs it, as long as no other desktop's manager does.
 *
 * Whoever owns the selection _XSETTINGS_S<screen> is the manager. Its window carries the property
 * _XSETTINGS_SETTINGS: a list of named values (whole numbers, strings, colours), with a serial
 * number that goes up with every change. Programs watch the property and take what changed.
 *
 *   Net/ThemeName      the GTK theme for the shapes (theme variable gtk-theme; empty: Adwaita,
 *                      or Adwaita-dark when the window colour is dark)
 *   Gtk/FontName       the theme's font, as GTK writes it ("Terminus 12")
 *   Xft/Antialias, Xft/Hinting, Xft/HintStyle, Xft/RGBA     how text is drawn
 *   Gtk/CursorThemeName, Gtk/CursorThemeSize               the pointer, if one is chosen
 *   Xft/DPI            optional (display/other-scale: off, same, or a factor): 96 × scale, in 1/1024 */
#include "bridges.h"
#include "pointer.h"
#include <math.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static Display *D;
static Window OWNER;
static Atom SETTINGS;
static unsigned long SERIAL;

/* ---- building the property: byte order, serial, count, then each setting ---- */
typedef struct {
    unsigned char *b;
    size_t len, cap;
} Buf;

static void put(Buf *b, const void *p, size_t n)
{
    if (b->len + n + 4 > b->cap)
        b->b = realloc(b->b, b->cap = (b->cap + n + 4) * 2);
    memcpy(b->b + b->len, p, n);
    b->len += n;
}

static void pad4(Buf *b)
{
    static const unsigned char z[4];
    put(b, z, (4 - b->len % 4) % 4);
}

static void put32(Buf *b, unsigned v)
{
    put(b, &v, 4);                  /* in our own byte order; the header says which */
}

static void head(Buf *b, int type, const char *name)
{
    unsigned char t[2] = { (unsigned char) type, 0 };
    unsigned short n = (unsigned short) strlen(name);
    put(b, t, 2);
    put(b, &n, 2);
    put(b, name, n);
    pad4(b);
    put32(b, (unsigned) SERIAL);    /* when it last changed: now, for all (simple, and allowed) */
}

static void set_int(Buf *b, const char *name, int v)
{
    head(b, 0, name);
    put32(b, (unsigned) v);
}

static void set_str(Buf *b, const char *name, const char *v)
{
    head(b, 1, name);
    put32(b, (unsigned) strlen(v));
    put(b, v, strlen(v));
    pad4(b);
}

static int pick(const char *v, const char *const *list, int n, int dflt)
{
    for (int i = 0; v && i < n; i++)
        if (!strcasecmp(v, list[i]))
            return i;
    return dflt;
}

void bridge_xsettings_update(SxApp *a)
{
    if (!OWNER)
        return;
    SERIAL++;
    /* the GTK theme: yours, or Adwaita in the theme's brightness */
    const char *gt = sx_theme_get("gtk-theme");
    double lum = (0.2126 * a->theme.bg.color.red + 0.7152 * a->theme.bg.color.green +
                  0.0722 * a->theme.bg.color.blue) / 65535.0;
    const char *theme = gt && *gt ? gt : lum < 0.5 ? "Adwaita-dark" : "Adwaita";
    char family[128], font[200];
    int pt, bold;
    bridge_font(sx_theme_get("font"), family, sizeof family, &pt, &bold);
    snprintf(font, sizeof font, "%s%s %d", family, bold ? " Bold" : "", pt);
    static const char *const HINT[] = { "none", "slight", "medium", "full" };
    static const char *const STYLE[] = { "hintnone", "hintslight", "hintmedium", "hintfull" };
    static const char *const RGBA[] = { "none", "rgb", "bgr", "vrgb", "vbgr" };
    int hint = pick(sx_theme_get("font-hinting"), HINT, 4, 1);
    const char *aa = sx_theme_get("font-antialias");
    const char *os = sx_setting_get("display", "other-scale");
    double dpi_scale = !os || !*os || !strcmp(os, "off") ? 0 : !strcmp(os, "same") ? a->scale : atof(os);
    int scaled = dpi_scale > 0, n = 7 + scaled;     /* the entries below: as many */
    char pointer[80];
    int psize;
    sx_pointer_get(pointer, sizeof pointer, &psize);
    sx_pointer_fill(pointer, sizeof pointer, &psize);
    n += 2 * (psize > 0);

    Buf b = { 0 };
    /* the byte order of this machine, which put32 writes in: 0 LSBFirst, 1 MSBFirst */
    unsigned one = 1;
    unsigned char order[4] = { *(unsigned char *) &one ? 0 : 1, 0, 0, 0 };
    put(&b, order, 4);
    put32(&b, (unsigned) SERIAL);
    put32(&b, (unsigned) n);
    set_str(&b, "Net/ThemeName", theme);
    set_str(&b, "Net/IconThemeName", bridge_icon_theme(a));
    set_str(&b, "Gtk/FontName", font);
    set_int(&b, "Xft/Antialias", !aa || strcasecmp(aa, "off") != 0);
    set_int(&b, "Xft/Hinting", hint > 0);
    set_str(&b, "Xft/HintStyle", STYLE[hint]);
    set_str(&b, "Xft/RGBA", RGBA[pick(sx_theme_get("font-subpixel"), RGBA, 5, 0)]);
    if (scaled)
        set_int(&b, "Xft/DPI", (int) lround(dpi_scale * 96 * 1024));
    if (psize) {
        set_str(&b, "Gtk/CursorThemeName", pointer);
        set_int(&b, "Gtk/CursorThemeSize", psize);
    }
    XChangeProperty(D, OWNER, SETTINGS, SETTINGS, 8, PropModeReplace, b.b, (int) b.len);
    XFlush(D);
    free(b.b);
}

int bridge_xsettings_start(SxApp *a)
{
    D = a->dpy;
    char name[32];
    snprintf(name, sizeof name, "_XSETTINGS_S%d", a->screen);
    Atom sel = XInternAtom(D, name, False);
    if (XGetSelectionOwner(D, sel) != None)
        return 0;                   /* another desktop's manager runs: it's theirs */
    SETTINGS = XInternAtom(D, "_XSETTINGS_SETTINGS", False);
    OWNER = XCreateSimpleWindow(D, a->root, -1, -1, 1, 1, 0, 0, 0);
    XSelectInput(D, OWNER, PropertyChangeMask);
    Time now = CurrentTime;
    XSetSelectionOwner(D, sel, OWNER, now);
    if (XGetSelectionOwner(D, sel) != OWNER) {
        XDestroyWindow(D, OWNER);
        OWNER = 0;
        return 0;
    }
    bridge_xsettings_update(a);
    /* tell the programs already running that there is a manager now */
    XEvent ev = { .xclient = { .type = ClientMessage, .window = a->root,
                               .message_type = XInternAtom(D, "MANAGER", False), .format = 32,
                               .data.l = { (long) now, (long) sel, (long) OWNER, 0, 0 } } };
    XSendEvent(D, a->root, False, StructureNotifyMask, &ev);
    XFlush(D);
    return 1;
}
