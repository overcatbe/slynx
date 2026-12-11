/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A theme preview: a theme, small. A desktop (its colour or gradient), a window on it with title
 * bar and its buttons as slynx-wm draws them, a sidebar, a field with the keyboard focus, a switch, a
 * list, buttons, text and quieter text, danger and fine; the wallpaper over the desktop, as strong as the theme says; the window's shadow when
 * the theme has shadows on (fades can't show in a still picture). It shows the live theme (and changes the moment a colour does), or a saved one
 * (sx_preview_set_file). */
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    SxWidget base;
    SxThemeFile *file;              /* a saved theme, or NULL: the live one */
    SxImage *wall;                  /* its wallpaper, read for this size; again when path or size change */
    char wall_path[1024];
    int wall_w, wall_h;
    unsigned long wall_tint;        /* in the theme's colours: accent and focus packed; 0 its own */
    SxImage *icon;                  /* slynxsys's, for the title bar */
} Preview;

static const char *get(Preview *pv, const char *name)
{
    return pv->file ? sx_theme_file_get(pv->file, name) : sx_theme_get(name);
}

/* a role's colour, by name */
static XftColor role(Preview *pv, const char *name)
{
    SxApp *a = pv->base.win->app;
    const char *v = get(pv, name);
    XftColor c;
    if (!v || !XftColorAllocName(a->dpy, a->visual, a->cmap, v, &c))
        c = a->theme.fg;
    return c;
}

static XRenderColor solid(XftColor c)
{
    XRenderColor rc = c.color;
    rc.alpha = 0xffff;
    return rc;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Preview *pv = (Preview *) w;
    SxApp *a = w->win->app;
    Display *d = a->dpy;
    XftColor bg = role(pv, "background"), surface = role(pv, "surface"), sidebar = role(pv, "background-dark");
    XftColor fg = role(pv, "foreground"), dim = role(pv, "dim");
    XftColor accent = role(pv, "accent"), border = role(pv, "border"), focus = role(pv, "focus");
    XftColor danger = role(pv, "danger"), ok = role(pv, "ok");
    /* text on the accent: dark or white, whichever reads (as the theme works it out) */
    double lum = (0.2126 * accent.color.red + 0.7152 * accent.color.green + 0.0722 * accent.color.blue) / 65535.0;
    XftColor accent_text;
    XftColorAllocName(d, a->visual, a->cmap, lum > 0.55 ? "#101014" : "#ffffff", &accent_text);
    const char *rv = get(pv, "radius");
    int r = sx_px(a, rv ? atoi(rv) : 3), u = sx_px(a, 1) > 0 ? sx_px(a, 1) : 1;
    sx_canvas_clip(c, w->x, w->y, w->w, w->h);

    /* the desktop */
    XRenderColor from = solid(role(pv, "desktop"));
    const char *mode = get(pv, "desktop-mode");
    if (mode && !strcmp(mode, "gradient")) {
        XRenderColor to = solid(role(pv, "desktop-to"));
        const char *dir = get(pv, "desktop-direction");
        int across = dir && !strcmp(dir, "horizontal");
        XLinearGradient lg = { { 0, 0 }, { XDoubleToFixed(across ? w->w : 0), XDoubleToFixed(across ? 0 : w->h) } };
        XFixed stops[2] = { XDoubleToFixed(0), XDoubleToFixed(1) };
        XRenderColor cols[2] = { from, to };
        Picture g = XRenderCreateLinearGradient(d, &lg, stops, cols, 2);
        XRenderComposite(d, PictOpSrc, g, None, c->pic, 0, 0, 0, 0, w->x, w->y, (unsigned) w->w, (unsigned) w->h);
        XRenderFreePicture(d, g);
    } else {
        XRenderFillRectangle(d, PictOpSrc, c->pic, &from, w->x, w->y, (unsigned) w->w, (unsigned) w->h);
    }
    {                               /* the wallpaper over it */
        const char *wp = get(pv, "desktop-picture"), *sv = get(pv, "desktop-picture-strength");
        int strength = sv && *sv ? atoi(sv) : 100;
        if (!wp)
            wp = "";
        /* in the theme's colours (desktop-picture-tint): accent → focus, as slynx-wm does it */
        const char *tv = get(pv, "desktop-picture-tint");
        unsigned long tint = 0;
        if (tv && (!strcmp(tv, "on") || !strcmp(tv, "yes") || !strcmp(tv, "true")))
            tint = 1ul | (unsigned long) (accent.color.red >> 8) << 8 | (unsigned long) (accent.color.green >> 8) << 16 |
                   (unsigned long) (accent.color.blue >> 8) << 24 | (unsigned long) (focus.color.red >> 8) << 32 |
                   (unsigned long) (focus.color.green >> 8) << 40 | (unsigned long) (focus.color.blue >> 8) << 48;
        if (strcmp(wp, pv->wall_path) || pv->wall_w != w->w || pv->wall_h != w->h || pv->wall_tint != tint) {
            if (pv->wall)
                sx_image_free(pv->wall);
            char file[1100];                /* a name only: from a wallpapers folder */
            sx_wallpaper_path(wp, file, sizeof file);
            pv->wall = !*file ? NULL
                     : tint ? sx_image_load_cover_tinted(a, file, w->w, w->h, &accent, &focus)
                            : sx_image_load_cover(a, file, w->w, w->h);
            snprintf(pv->wall_path, sizeof pv->wall_path, "%s", wp);
            pv->wall_w = w->w, pv->wall_h = w->h, pv->wall_tint = tint;
        }
        sx_image_cover(pv->wall, c->pic, w->x, w->y, w->w, w->h, strength > 100 ? 100 : strength);
    }

    /* a window, left of the middle: the wallpaper stays in view on the right */
    int big = w->h > sx_px(a, 380);    /* a large preview: the usual font, not the small one */
    XftFont *f = big ? a->font : a->font_small, *hf = big ? a->font_heading : a->font;
    int fh = sx_font_height(f), pad = sx_px(a, big ? 9 : 7);
    int wx = w->x + w->w * 7 / 100, wy = w->y + w->h * 11 / 100, ww = w->w * 63 / 100, wh = w->h * 78 / 100;
    const char *ts = sx_theme_get("title-size");   /* yours (Appearance → Fonts), in every theme */
    double grow = ts && !strcmp(ts, "biggest") ? 1.6 : ts && !strcmp(ts, "bigger") ? 1.3 : 1.0;
    int th = (int) ((fh + pad + sx_px(a, 2)) * grow);
    {                               /* its shadow, when the theme has them: like slynx-wm's, small */
        const char *sv = get(pv, "shadows");
        if (sv && (!strcasecmp(sv, "on") || !strcasecmp(sv, "yes") || !strcasecmp(sv, "true") ||
                   !strcmp(sv, "1"))) {
            /* rings a pixel apart, the inner ones darker: together they fade out from the window's
             * edge the way slynx-wm's does (smoothstep, to nothing), corners rounded off by leaving
             * them out. dark(e): how dark it is e pixels out. */
            int R = sx_px(a, 12) > 3 ? sx_px(a, 12) : 3, dy = sx_px(a, 3);
            int x0 = wx - u, y0 = wy - u + dy, x1 = wx + ww + u, y1 = wy + wh + u + dy;
            for (int e = R; e >= 1; e--) {
                double t0 = 1 - (double) (e - 1) / R, t1 = 1 - (double) e / R;
                double d0 = 0.26 * t0 * t0 * (3 - 2 * t0), d1 = 0.26 * t1 * t1 * (3 - 2 * t1);
                double k = 1 - (1 - d0) / (1 - d1);     /* this ring's share, over the ones outside it */
                XRenderColor ink = { 0, 0, 0, (unsigned short) (0xffff * k) };
                int cr = e / 2 + 1;     /* the ring's outline, its corners cut: three parts, no overlap */
                unsigned wide = (unsigned) (x1 - x0 + 2 * e), narrow = (unsigned) (x1 - x0 + 2 * (e - cr));
                XRenderFillRectangle(d, PictOpOver, c->pic, &ink, x0 - e + cr, y0 - e, narrow, (unsigned) cr);
                XRenderFillRectangle(d, PictOpOver, c->pic, &ink, x0 - e, y0 - e + cr, wide,
                                     (unsigned) (y1 - y0 + 2 * (e - cr)));
                XRenderFillRectangle(d, PictOpOver, c->pic, &ink, x0 - e + cr, y1 + e - cr, narrow, (unsigned) cr);
            }
        }
    }
    sx_fill(c, &border, wx - u, wy - u, ww + 2 * u, wh + 2 * u);
    /* the title bar as slynx-wm draws a window with the focus: its icon and title, and on the right
     * × close, □ maximise, – minimise, the pin */
    /* the 3D look as the theme has it (live: the one in use; a saved one: its "bevel", or the old
     * bevel-style / bevel-strength): its title bar and buttons raised, the field sunk */
    int bev = 0;
    if (!pv->file) {
        bev = a->theme.bevel;
    } else {
        const char *bv = get(pv, "bevel"), *bs = get(pv, "bevel-style");
        if (bv && *bv)
            bev = atoi(bv);
        else if (bs && (!strcmp(bs, "soft") || !strcmp(bs, "glow")))
            bev = get(pv, "bevel-strength") ? atoi(get(pv, "bevel-strength")) : 0;
    }
    const XftColor *roles[5] = { &bg, &surface, &sidebar, &fg, &border };
    sx_fill(c, &surface, wx, wy, ww, th);
    sx_bevel_colors(c, roles, bev, &surface, wx, wy, ww, th, 0, 0);
    int is = (int) (fh * grow);
    if (pv->icon && pv->icon->h != is) {   /* the size changed: read it again */
        sx_image_free(pv->icon);
        pv->icon = NULL;
    }
    if (!pv->icon)
        pv->icon = sx_icon_load(a, "slynxsys", is);
    int tx = wx + pad;
    if (pv->icon) {
        sx_image_draw(c, pv->icon, tx, wy + (th - is) / 2, is, is);
        tx += is + pad / 2;
    }
    sx_text(c, f, &fg, tx, wy + (th - fh) / 2, "slynxsys");
    {
        int bw = th + sx_px(a, 4);
        double s = th / 5.0, lw = u * 1.0;
        for (int which = 1; which <= 4; which++) {
            double cx = wx + ww - which * bw + bw / 2.0, cy = wy + th / 2.0;
            if (which == 1) {
                sx_line(c, &fg, cx - s, cy - s, cx + s, cy + s, lw * 1.2);
                sx_line(c, &fg, cx - s, cy + s, cx + s, cy - s, lw * 1.2);
            } else if (which == 2) {
                double h = s * 0.9;
                sx_fill(c, &fg, (int) (cx - h), (int) (cy - h), (int) (2 * h), (int) lw);
                sx_fill(c, &fg, (int) (cx - h), (int) (cy + h - lw), (int) (2 * h), (int) lw);
                sx_fill(c, &fg, (int) (cx - h), (int) (cy - h), (int) lw, (int) (2 * h));
                sx_fill(c, &fg, (int) (cx + h - lw), (int) (cy - h), (int) lw, (int) (2 * h));
            } else if (which == 3) {
                double h = s * 0.9;
                sx_fill(c, &fg, (int) (cx - h), (int) (cy + h - lw), (int) (2 * h), (int) (lw * 1.2 + 0.5));
            } else {                    /* the pin: a ring for its head, its needle slanted */
                double hx = cx + s * 0.3, hy = cy - s * 0.3, pr = s * 0.5;
                sx_line(c, &fg, hx - pr * 0.7, hy + pr * 0.7, cx - s * 0.9, cy + s * 0.9, lw * 1.3);
                sx_circle(c, &fg, hx, hy, pr);
                sx_circle(c, &surface, hx, hy, pr - lw * 1.3);
            }
        }
    }
    sx_fill(c, &bg, wx, wy + th, ww, wh - th);
    /* the sidebar, one page chosen */
    int sb = ww * 27 / 100, rowh = fh + pad;
    sx_fill(c, &sidebar, wx, wy + th, sb, wh - th);
    const char *items[] = { _("Appearance"), _("Programs"), _("System"), _("Security") };
    for (int i = 0; i < 4; i++) {
        int iy = wy + th + pad + i * rowh;
        if (i == 0) {
            XftColor tint;
            sx_color_mix(a, &sidebar, &accent, 16, &tint);
            sx_fill(c, &tint, wx, iy, sb, rowh);
            sx_fill(c, &accent, wx, iy, sx_px(a, 3), rowh);
        }
        sx_text(c, f, i == 0 ? &fg : &dim, wx + pad + sx_px(a, 2), iy + (rowh - fh) / 2, items[i]);
    }
    /* the page: a heading and a hint, a field with the focus, a switch, a list, its buttons */
    int px = wx + sb + pad + sx_px(a, 2), py = wy + th + pad, pw = wx + ww - pad - px;
    sx_text(c, hf, &fg, px, py, _("Appearance"));
    py += sx_font_height(hf) + pad / 3;
    sx_text(c, f, &dim, px, py, _("quieter text, a hint"));
    py += fh + pad;
    int ch = fh + pad * 2 / 3, fw = pw * 3 / 5;
    sx_rrect_border(c, &surface, &focus, px, py, fw, ch, r, u);     /* thin: the preview is small */
    sx_bevel_colors(c, roles, bev, &surface, px + u, py + u, fw - 2 * u, ch - 2 * u, r > u ? r - u : 0, 1);
    sx_text(c, f, &fg, px + pad / 2, py + (ch - fh) / 2, _("a field"));
    /* a switch, on: the pill in the accent, its knob on the right */
    int sw = ch * 17 / 10, sh = ch * 7 / 10, sx0 = px + fw + pad, sy0 = py + (ch - sh) / 2;
    if (sx0 + sw < px + pw) {
        sx_rrect(c, &accent, sx0, sy0, sw, sh, sh / 2);
        sx_circle(c, &accent_text, sx0 + sw - sh / 2.0, sy0 + sh / 2.0, sh / 2.0 - 2 * u);
    }
    py += ch + pad;
    /* a list down to the buttons, its second row chosen */
    const char *rows[] = { "mars", "slynx", "sunny", "ocean", "forest", "night", "paper", "dusk", "moss", "sand",
                           "ember", "frost" };
    for (int i = 0; i < 12 && py + rowh < wy + wh - ch - 2 * pad; i++) {
        if (i == 1) {
            XftColor tint;
            sx_color_mix(a, &bg, &accent, 16, &tint);
            sx_fill(c, &tint, px, py, pw, rowh);
            sx_fill(c, &accent, px, py, sx_px(a, 2), rowh);
        } else {
            XftColor line;
            sx_color_mix(a, &bg, &border, 60, &line);
            sx_fill(c, &line, px, py + rowh - u, pw, u);
        }
        sx_text(c, f, i == 1 ? &fg : &dim, px + pad, py + (rowh - fh) / 2, rows[i]);
        py += rowh;
    }
    /* Revert and Apply at the bottom right; a fine and a danger mark at the left */
    int by = wy + wh - ch - pad;
    int bw = sx_text_width(a, f, _("Apply")) + 2 * pad;
    sx_rrect(c, &accent, px + pw - bw, by, bw, ch, r);
    sx_bevel_colors(c, roles, bev, &accent, px + pw - bw, by, bw, ch, r, 0);
    sx_text(c, f, &accent_text, px + pw - bw + pad, by + (ch - fh) / 2, _("Apply"));
    int b2 = sx_text_width(a, f, _("Revert")) + 2 * pad;
    sx_rrect_border(c, &surface, &border, px + pw - bw - pad / 2 - b2, by, b2, ch, r, u);
    sx_bevel_colors(c, roles, bev, &surface, px + pw - bw - pad / 2 - b2 + u, by + u, b2 - 2 * u, ch - 2 * u,
                    r > u ? r - u : 0, 0);
    sx_text(c, f, &fg, px + pw - bw - pad / 2 - b2 + pad, by + (ch - fh) / 2, _("Revert"));
    double dr = fh / 3.5;
    sx_circle(c, &ok, px + dr, by + ch / 2.0, dr);
    sx_circle(c, &danger, px + 3.5 * dr, by + ch / 2.0, dr);
    sx_canvas_unclip(c);
}

static void size(SxWidget *w, int *width, int *height)
{
    *width = sx_px(w->win->app, 480);           /* a screen, small: 16:10 */
    *height = sx_px(w->win->app, 300);
}

static void destroy(SxWidget *w)
{
    sx_theme_file_free(((Preview *) w)->file);
    if (((Preview *) w)->wall)
        sx_image_free(((Preview *) w)->wall);
    if (((Preview *) w)->icon)
        sx_image_free(((Preview *) w)->icon);
}

static int height_for(SxWidget *w, int width)  /* a screen's shape at any width */
{
    (void) w;
    return width * 10 / 16;
}

static const SxClass PREVIEW = { .name = "theme preview", .paint = paint, .size = size, .destroy = destroy,
                                 .height_for = height_for };

SxWidget *sx_preview_new(SxWindow *win)
{
    Preview *pv = calloc(1, sizeof *pv);
    pv->base.cls = &PREVIEW;
    pv->base.visible = 1;
    sx_window_add(win, &pv->base);
    return &pv->base;
}

void sx_preview_set_file(SxWidget *w, const char *path)
{
    Preview *pv = (Preview *) w;
    sx_theme_file_free(pv->file);
    pv->file = path ? sx_theme_file_load(path) : NULL;
    sx_widget_redraw(w);
}
