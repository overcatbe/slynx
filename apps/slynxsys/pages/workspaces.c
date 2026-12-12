/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Appearance → Workspaces: how many, and a tiling template for each that wants one.
 * Pick a workspace, a shape (halves, top and bottom, thirds,
 * 2×2), drag its dividers in the picture, a program for each zone (a folder for terminals), Save:
 * ~/.config/slynx/wm, slynx-wm takes it at once (apps/wm/tiling.c reads the same lines).
 * Remove: a real reset, the workspace's windows close and its setup is forgotten. */
#include "../sys.h"
#include "../../wm/tiling.h"
#include <X11/Xatom.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define G_ZONE 50                       /* zone z's row: form group G_ZONE + z */
#define G_TILED 54                      /* what only a workspace with a template shows */
#define G_FREE 55                       /* what a free one (no template) shows instead */

typedef struct {
    int kind;
    double a, b;
    int gap;                            /* px, 0 … 32 */
    int prog[TILE_MAX_ZONES];           /* index into W.apps + 1, 0 none */
    char dir[TILE_MAX_ZONES][256];
} Edit;

typedef struct {
    SxWidget base;
    int drag;                           /* 0 none, 1 divider a, 2 divider b, 3 both (2×2's middle) */
} Pic;

static struct {
    SysForm *form;
    unsigned token;
    SxProgram **apps;
    int n_apps;
    const char **names;                 /* "—" and each program's name, for the dropdowns */
    Edit e[TILE_MAX_DESKS];
    int desk;                           /* the one shown */
    int filling;                        /* putting values into the controls: no "changed" */
    int dirty;                          /* changed, not saved */
    SxWidget *desk_radio[TILE_MAX_DESKS], *count_radio[TILE_MAX_DESKS], *shape[5], *pic;
    SxWidget *app[TILE_MAX_ZONES], *dir[TILE_MAX_ZONES], *remove, *gap;
} W;

static const char *const KINDS[] = { "", "halves", "vhalves", "thirds", "2x2" };

static int zones_of(int kind)
{
    static const int N[] = { 0, 2, 2, 3, 4 };
    return N[kind];
}

static void defaults(Edit *e)
{
    e->a = e->kind == TILE_THIRDS ? 1.0 / 3 : 0.5;
    e->b = e->kind == TILE_THIRDS ? 2.0 / 3 : 0.5;
}

/* what the file says, into W.e (tiling.c reads it as slynx-wm does) */
static void read_all(void)
{
    tiling_load();
    for (int d = 0; d < TILE_MAX_DESKS; d++) {
        Edit *e = &W.e[d];
        memset(e, 0, sizeof *e);
        e->kind = TILES[d].kind;
        e->a = TILES[d].a, e->b = TILES[d].b;
        e->gap = TILES[d].gap;
        for (int z = 0; z < TILE_MAX_ZONES; z++) {
            snprintf(e->dir[z], sizeof e->dir[z], "%s", TILES[d].dir[z]);
            for (int i = 0; i < W.n_apps; i++)
                if (TILES[d].app[z][0] && !strcmp(W.apps[i]->id, TILES[d].app[z]))
                    e->prog[z] = i + 1;
        }
    }
}

/* ---- the picture: the screen, its zones, the dividers to drag ---- */
static void screen_box(SxWidget *w, int *x, int *y, int *bw, int *bh)
{
    SxApp *a = w->win->app;
    int m = sx_px(a, 12);
    double sw = DisplayWidth(a->dpy, a->screen), sh = DisplayHeight(a->dpy, a->screen);
    double sc = fmin((w->w - 2 * m) / sw, (w->h - 2 * m) / sh);
    *bw = (int) (sw * sc), *bh = (int) (sh * sc);
    *x = w->x + (w->w - *bw) / 2, *y = w->y + (w->h - *bh) / 2;
}

static void zone_box(const Edit *e, int z, int x, int y, int bw, int bh, int *zx, int *zy, int *zw, int *zh)
{
    TileDesk keep = TILES[0];           /* tiling_rect works on TILES: borrow slot 0 for a moment */
    TILES[0].kind = e->kind, TILES[0].a = e->a, TILES[0].b = e->b;
    SxApp *a = W.pic->win->app;         /* the gap as small as the picture is */
    TILES[0].gap = e->gap ? (int) (e->gap * (double) bw / DisplayWidth(a->dpy, a->screen) + 0.5) : 0;
    if (e->gap && TILES[0].gap < 2)
        TILES[0].gap = 2;
    tiling_rect(0, z, x, y, bw, bh, zx, zy, zw, zh);
    TILES[0] = keep;
}

static void pic_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    Pic *p = (Pic *) w;
    Edit *e = &W.e[W.desk];
    sx_rrect(c, &t->sidebar, w->x, w->y, w->w, w->h, sx_px(a, t->radius));
    int x, y, bw, bh;
    screen_box(w, &x, &y, &bw, &bh);
    sx_fill(c, &t->border, x - 1, y - 1, bw + 2, bh + 2);
    sx_fill(c, &t->bg, x, y, bw, bh);
    XftFont *small = a->font_small ? a->font_small : a->font;
    if (!e->kind) {
        const char *s = _("Free: no template");
        sx_text(c, a->font, &t->dim, x + (bw - sx_text_width(a, a->font, s)) / 2,
                y + (bh - sx_font_height(a->font)) / 2, s);
        return;
    }
    int lw = sx_px(a, 1) > 0 ? sx_px(a, 1) : 1;
    for (int z = 0; z < zones_of(e->kind); z++) {
        int zx, zy, zw, zh;
        zone_box(e, z, x, y, bw, bh, &zx, &zy, &zw, &zh);
        sx_fill(c, &t->surface, zx + lw, zy + lw, zw - 2 * lw, zh - 2 * lw);
        char label[160], fit[160];
        if (e->prog[z])
            snprintf(label, sizeof label, "%d  %s", z + 1, W.apps[e->prog[z] - 1]->name);
        else
            snprintf(label, sizeof label, "%d", z + 1);
        sx_text_fit(a, small, label, zw - sx_px(a, 8), fit, sizeof fit);
        sx_text(c, small, &t->fg, zx + (zw - sx_text_width(a, small, fit)) / 2,
                zy + (zh - sx_font_height(small)) / 2, fit);
    }
    /* the dividers: accent while dragged, a percentage beside them */
    const XftColor *ink = p->drag ? &t->accent : &t->dim;
    int ax = x + (int) (bw * e->a + 0.5), bx = x + (int) (bw * e->b + 0.5);
    int ay = y + (int) (bh * e->a + 0.5), by = y + (int) (bh * e->b + 0.5);
    char pc[16];
    if (e->kind == TILE_HALVES || e->kind == TILE_THIRDS || e->kind == TILE_QUAD) {
        sx_line(c, ink, ax, y, ax, y + bh, 2 * lw);
        if (p->drag & 1) {
            snprintf(pc, sizeof pc, "%d %%", (int) (e->a * 100 + 0.5));
            sx_text(c, small, &t->accent, ax + sx_px(a, 4), y + sx_px(a, 4), pc);
        }
    }
    if (e->kind == TILE_THIRDS) {
        sx_line(c, ink, bx, y, bx, y + bh, 2 * lw);
        if (p->drag & 2) {
            snprintf(pc, sizeof pc, "%d %%", (int) (e->b * 100 + 0.5));
            sx_text(c, small, &t->accent, bx + sx_px(a, 4), y + sx_px(a, 4), pc);
        }
    }
    if (e->kind == TILE_VHALVES) {
        sx_line(c, ink, x, ay, x + bw, ay, 2 * lw);
        if (p->drag) {
            snprintf(pc, sizeof pc, "%d %%", (int) (e->a * 100 + 0.5));
            sx_text(c, small, &t->accent, x + sx_px(a, 4), ay + sx_px(a, 4), pc);
        }
    }
    if (e->kind == TILE_QUAD) {
        sx_line(c, ink, x, by, x + bw, by, 2 * lw);
        sx_circle(c, p->drag == 3 ? &t->accent : &t->fg, ax, by, sx_px(a, 5));   /* the middle point */
        if (p->drag & 2) {
            snprintf(pc, sizeof pc, "%d %%", (int) (e->b * 100 + 0.5));
            sx_text(c, small, &t->accent, x + sx_px(a, 4), by + sx_px(a, 4), pc);
        }
    }
}

static void pic_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_px(a, 420);
    *height = (int) (*width * (double) DisplayHeight(a->dpy, a->screen) / DisplayWidth(a->dpy, a->screen)) +
              sx_px(a, 24);
}

static void changed(void)
{
    if (W.filling)
        return;
    W.dirty = 1;
    sx_widget_redraw(W.pic);
    form_show_apply(W.form, 1);
    form_changed(W.form);
}

static void pic_press(SxWidget *w, int px, int py, int button)
{
    Pic *p = (Pic *) w;
    Edit *e = &W.e[W.desk];
    if (button != Button1 || !e->kind)
        return;
    int x, y, bw, bh;
    screen_box(w, &x, &y, &bw, &bh);
    int mx = px + w->x, my = py + w->y, near = sx_px(w->win->app, 8);
    int ax = x + (int) (bw * e->a), bx = x + (int) (bw * e->b), ay = y + (int) (bh * e->a), by = y + (int) (bh * e->b);
    p->drag = 0;
    if (e->kind == TILE_QUAD && abs(mx - ax) < 2 * near && abs(my - by) < 2 * near)
        p->drag = 3;
    else if ((e->kind == TILE_HALVES || e->kind == TILE_THIRDS || e->kind == TILE_QUAD) && abs(mx - ax) < near)
        p->drag = 1;
    else if (e->kind == TILE_THIRDS && abs(mx - bx) < near)
        p->drag = 2;
    else if (e->kind == TILE_VHALVES && abs(my - ay) < near)
        p->drag = 1;
    else if (e->kind == TILE_QUAD && abs(my - by) < near)
        p->drag = 2;
    sx_widget_redraw(w);
}

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void pic_drag(SxWidget *w, int px, int py)
{
    Pic *p = (Pic *) w;
    Edit *e = &W.e[W.desk];
    if (!p->drag)
        return;
    int x, y, bw, bh;
    screen_box(w, &x, &y, &bw, &bh);
    double fx = (double) (px + w->x - x) / bw, fy = (double) (py + w->y - y) / bh;
    fx = round(fx * 100) / 100, fy = round(fy * 100) / 100;     /* whole percent */
    if (e->kind == TILE_VHALVES)
        e->a = clampd(fy, 0.1, 0.9);
    else if (e->kind == TILE_THIRDS) {
        if (p->drag == 1)
            e->a = clampd(fx, 0.1, e->b - 0.1);
        else
            e->b = clampd(fx, e->a + 0.1, 0.9);
    } else {
        if (p->drag & 1)
            e->a = clampd(fx, 0.1, 0.9);
        if (p->drag & 2)
            e->b = clampd(fy, 0.1, 0.9);
    }
    changed();
}

static void pic_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    ((Pic *) w)->drag = 0;
    sx_widget_redraw(w);
}

static const SxClass PIC = { .name = "zones", .paint = pic_paint, .size = pic_size, .press = pic_press,
                             .drag = pic_drag, .release = pic_release };

/* ---- the controls ---- */
static void show_desk(void)
{
    Edit *e = &W.e[W.desk];
    W.filling = 1;
    for (int k = 0; k < 5; k++)
        sx_check_set(W.shape[k], k == e->kind);
    sx_slider_set(W.gap, e->gap);
    for (int z = 0; z < TILE_MAX_ZONES; z++) {
        sx_dropdown_set(W.app[z], e->prog[z]);
        sx_entry_set(W.dir[z], e->dir[z]);
        form_show_group(W.form, G_ZONE + z, z < zones_of(e->kind));
    }
    form_show_group(W.form, G_TILED, e->kind != 0);
    form_show_group(W.form, G_FREE, e->kind == 0);
    W.filling = 0;
    sx_widget_redraw(W.pic);
    sx_window_relayout(form_window(W.form));
}

static void on_desk(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    W.desk = (int) (intptr_t) data;
    show_desk();
}

static void on_shape(SxWidget *w, void *data)
{
    if (!sx_check_get(w) || W.filling)
        return;
    Edit *e = &W.e[W.desk];
    int kind = (int) (intptr_t) data;
    if (kind == e->kind)
        return;
    e->kind = kind;
    defaults(e);
    changed();
    show_desk();
}

static void on_gap(SxWidget *w, void *data)
{
    (void) data;
    if (W.filling)
        return;
    W.e[W.desk].gap = sx_slider_get(w);
    changed();
}

static void on_app(SxWidget *w, void *data)
{
    if (W.filling)
        return;
    W.e[W.desk].prog[(intptr_t) data] = sx_dropdown_get(w);
    changed();
}

static void on_dir(SxWidget *w, void *data)
{
    if (W.filling)
        return;
    Edit *e = &W.e[W.desk];
    snprintf(e->dir[(intptr_t) data], sizeof e->dir[0], "%s", sx_entry_get(w));
    changed();
}

/* a switch of slynx-wm's, off by default: saved at once like everything on this page (no Apply
 * here), so it holds after a reboot */
static void on_wm_switch(SxWidget *w, void *data)
{
    const char *key = data;
    if (sx_check_get(w))
        sx_setting_put("wm", key, "on");
    else
        sx_setting_remove("wm", key);   /* off is the default: no line at all */
    sys_status(sx_settings_save(w->win->app, "wm") ? _("Saved: the window manager changes now.")
                                                    : _("Couldn't write ~/.config/slynx/wm."));
}

static void wm_switch(SysForm *f, const char *text, const char *key)
{
    SxWidget *t = sx_toggle_new(form_window(f), _(text), sx_setting_bool("wm", key, 0));
    sx_widget_on_change(t, on_wm_switch, (void *) key);
    form_line_left(f, &t, 1);
}

/* how many: saved at once, as before (it was on Screen) */
static void on_count(SxWidget *w, void *data)
{
    if (!sx_check_get(w) || W.filling)
        return;
    char n[12];
    int count = (int) (intptr_t) data + 1;
    snprintf(n, sizeof n, "%d", count);
    sx_setting_put("wm", "workspaces", n);
    sys_status(sx_settings_save(w->win->app, "wm") ? _("Saved: the window manager changes now.")
                                                    : _("Couldn't write ~/.config/slynx/wm."));
    for (int d = 0; d < TILE_MAX_DESKS; d++)
        sx_widget_disable(W.desk_radio[d], d >= count);
}

/* every workspace's template into ~/.config/slynx/wm */
static void put_all(void)
{
    for (int d = 0; d < TILE_MAX_DESKS; d++) {
        Edit *e = &W.e[d];
        char key[32], val[320];
        snprintf(key, sizeof key, "tiling-%d", d + 1);
        if (e->kind) {
            if (e->kind == TILE_THIRDS || e->kind == TILE_QUAD)
                snprintf(val, sizeof val, "%s %.2f %.2f", KINDS[e->kind], e->a, e->b);
            else
                snprintf(val, sizeof val, "%s %.2f", KINDS[e->kind], e->a);
        } else {
            val[0] = 0;
        }
        if (val[0])
            sx_setting_put("wm", key, val);
        else
            sx_setting_remove("wm", key);   /* free: no line at all */
        snprintf(key, sizeof key, "tiling-%d-gap", d + 1);
        snprintf(val, sizeof val, "%d", e->gap);
        if (e->kind && e->gap)
            sx_setting_put("wm", key, val);
        else
            sx_setting_remove("wm", key);
        for (int z = 0; z < TILE_MAX_ZONES; z++) {
            snprintf(key, sizeof key, "tiling-%d-zone%d", d + 1, z + 1);
            val[0] = 0;
            if (z < zones_of(e->kind) && e->prog[z])
                snprintf(val, sizeof val, "%s%s%s", W.apps[e->prog[z] - 1]->id, e->dir[z][0] ? " " : "", e->dir[z]);
            if (val[0])
                sx_setting_put("wm", key, val);
            else
                sx_setting_remove("wm", key);
        }
    }
}

/* the windows on workspace d (EWMH: _NET_CLIENT_LIST, each one's _NET_WM_DESKTOP); close: asked nicely */
static int windows_on(SxApp *a, int d, int close)
{
    Atom type;
    int fmt, n = 0;
    unsigned long count, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(a->dpy, a->root, XInternAtom(a->dpy, "_NET_CLIENT_LIST", False), 0, 1024, False,
                           XA_WINDOW, &type, &fmt, &count, &after, &data) != Success || !data)
        return 0;
    Window *wins = (Window *) data;
    for (unsigned long i = 0; i < count; i++) {
        unsigned char *dd = NULL;
        unsigned long nn;
        if (XGetWindowProperty(a->dpy, wins[i], XInternAtom(a->dpy, "_NET_WM_DESKTOP", False), 0, 1, False,
                               XA_CARDINAL, &type, &fmt, &nn, &after, &dd) == Success && dd) {
            if (nn == 1 && *(long *) dd == d) {
                n++;
                if (close) {
                    XEvent ev = { 0 };
                    ev.xclient.type = ClientMessage;
                    ev.xclient.window = wins[i];
                    ev.xclient.message_type = XInternAtom(a->dpy, "_NET_CLOSE_WINDOW", False);
                    ev.xclient.format = 32;
                    ev.xclient.data.l[1] = 2;
                    XSendEvent(a->dpy, a->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
                }
            }
            XFree(dd);
        }
    }
    XFree(data);
    XFlush(a->dpy);
    return n;
}

static void removed(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    int d = (int) (intptr_t) data;
    if (button != 1 || !sys_form_is(W.form, W.token))
        return;
    SxApp *a = form_window(W.form)->app;
    windows_on(a, d, 1);
    memset(&W.e[d], 0, sizeof W.e[d]);
    put_all();
    W.dirty = 0;
    sys_status(sx_settings_save(a, "wm") ? _("Removed: the workspace is free again.")
                                          : _("Couldn't write ~/.config/slynx/wm."));
    form_clean(W.form);
    form_show_apply(W.form, 0);
    if (W.desk == d)
        show_desk();
}

static void on_remove(SxWidget *w, void *data)
{
    (void) data;
    int d = W.desk;
    SxApp *a = w->win->app;
    int n = windows_on(a, d, 0);
    char text[400];
    if (n)
        snprintf(text, sizeof text,
                 ngettext("Remove the template from workspace %d? Its window closes and its setup is forgotten.",
                          "Remove the template from workspace %d? Its %d windows close and its setup is forgotten.",
                          (unsigned long) n), d + 1, n);
    else
        snprintf(text, sizeof text, _("Remove the template from workspace %d? Its setup is forgotten."), d + 1);
    static const char *BUTTONS[2];
    BUTTONS[0] = _("Cancel"), BUTTONS[1] = _("Remove");
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(a, w->win, _("Remove template"), text, BUTTONS, 2, &o, removed, (void *) (intptr_t) d);
}

/* Save (Apply): all of them; slynx-wm hears it and puts the windows */
int workspaces_apply(SxApp *app, char *msg, int len)
{
    put_all();
    if (!sx_settings_save(app, "wm")) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't write ~/.config/slynx/wm."));
        return 0;
    }
    W.dirty = 0;
    snprintf(msg, (size_t) len, "%s", _("Saved: the window manager changes now."));
    return 1;
}

int workspaces_changed(void)
{
    return W.dirty;
}

void workspaces_revert(void)
{
    if (!W.form)
        return;
    read_all();
    W.dirty = 0;
    show_desk();
}

void workspaces_build(SysForm *f)
{
    SxWindow *win = form_window(f);
    W.form = f;
    W.token = form_token(f);
    if (!W.apps) {
        W.apps = sx_programs_load(&W.n_apps);
        W.names = calloc((size_t) W.n_apps + 1, sizeof *W.names);
        W.names[0] = "—";
        for (int i = 0; i < W.n_apps; i++)
            W.names[i + 1] = W.apps[i]->name;
    }
    read_all();
    int count = sx_setting_int("wm", "workspaces", 1, 1, TILE_MAX_DESKS);
    if (W.desk >= count)
        W.desk = 0;

    form_column(f, 0);
    form_heading(f, N_("Workspaces"));
    {
        static const char *const N[TILE_MAX_DESKS] = { "1", "2", "3", "4", "5", "6", "7", "8" };
        for (int i = 0; i < TILE_MAX_DESKS; i++) {
            W.count_radio[i] = sx_radio_new(win, N[i], 97, i + 1 == count);
            sx_widget_on_change(W.count_radio[i], on_count, (void *) (intptr_t) i);
        }
        form_line(f, N_("How many"), W.count_radio, TILE_MAX_DESKS);
        /* the others' windows as chips under this one's pictures (slynx-wm reads it when Alt+Tab
         * starts); the wheel on the bare desktop goes through them (read on every scroll) */
        wm_switch(f, N_("Alt+Tab: windows of all workspaces"), "alttab-all");
        wm_switch(f, N_("Scroll on the desktop changes workspace"), "desk-scroll");
        for (int i = 0; i < TILE_MAX_DESKS; i++) {
            W.desk_radio[i] = sx_radio_new(win, N[i], 120, i == W.desk);
            sx_widget_disable(W.desk_radio[i], i >= count);
            sx_widget_on_change(W.desk_radio[i], on_desk, (void *) (intptr_t) i);
        }
        form_line(f, N_("Template for"), W.desk_radio, TILE_MAX_DESKS);
    }
    static const char *const SHAPES[5] = { N_("Free"), N_("Halves"), N_("Top and bottom"), N_("Thirds"), N_("2×2") };
    for (int k = 0; k < 5; k++) {
        W.shape[k] = sx_radio_new(win, _(SHAPES[k]), 121, 0);
        sx_widget_on_change(W.shape[k], on_shape, (void *) (intptr_t) k);
    }
    form_line(f, N_("Shape"), W.shape, 5);
    form_group(f, G_TILED);
    W.gap = sx_slider_new(win, 0, 32, 0, _("px"));
    sx_widget_on_change(W.gap, on_gap, NULL);
    form_row(f, N_("Gap"), W.gap);
    form_group(f, 0);
    Pic *p = calloc(1, sizeof *p);
    p->base.cls = &PIC;
    p->base.visible = 1;
    sx_window_add(win, &p->base);
    W.pic = &p->base;
    form_wide(f, W.pic);
    form_text(f, N_("Drag the lines (2×2: also the point where they cross). Ctrl+Alt+1 … 8 switches workspaces; "
                 "with Shift the window goes along."));

    form_column(f, 1);
    form_heading(f, N_("Zones"));
    form_group(f, G_FREE);
    form_text(f, N_("Free workspace: no tiling, windows open where they like."));
    form_group(f, 0);
    for (int z = 0; z < TILE_MAX_ZONES; z++) {
        form_group(f, G_ZONE + z);
        W.app[z] = sx_dropdown_new(win, W.names, W.n_apps + 1, 0);
        sx_widget_on_change(W.app[z], on_app, (void *) (intptr_t) z);
        W.dir[z] = sx_entry_new(win, "", _("folder (terminals)"));
        sx_entry_live(W.dir[z], 1);
        sx_widget_on_change(W.dir[z], on_dir, (void *) (intptr_t) z);
        sx_entry_paths(W.dir[z], 1);
        static const char *const ZN[TILE_MAX_ZONES] = { N_("Zone 1"), N_("Zone 2"), N_("Zone 3"), N_("Zone 4") };
        SxWidget *two[2] = { W.app[z], W.dir[z] };
        form_line(f, ZN[z], two, 2);
    }
    form_group(f, G_TILED);
    form_text(f, N_("A program for a zone starts there when you log in. Anything else you open here takes an "
                 "empty zone, else a tab in the zone you work in. Drag a window or a tab to another zone; "
                 "nothing floats here. Tabs: a click or Super+PgUp / PgDn."));
    W.remove = sx_button_new(win, _("Remove template …"), SX_BUTTON_DANGER);
    sx_widget_on_change(W.remove, on_remove, NULL);
    form_line_left(f, &W.remove, 1);
    form_group(f, 0);
    form_column(f, 0);
}

void workspaces_shown(void)
{
    if (W.form)
        show_desk();
}
