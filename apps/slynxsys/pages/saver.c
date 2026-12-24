/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Programs → slynxsaver: what the screensaver shows (~/.config/slynx/saver). When it comes
 * is set on System → Power, with dimming, the screen going off and the lock.
 *
 *   Test now, Power…   the screensaver full screen at once, as the page has it now (before Apply
 *                      too; a key, a click or the mouse ends it); the way to Power (the minutes)
 *   Shows        the slynx clock, an analog clock (a round face without numbers), the slynx logo (on black, in the theme's colours, drifting),
 *                pictures from a folder (shuffled, one every so often), fortunes (as slynxlock
 *                has them set: slynxlock… goes there), or a command of your own (it gets the
 *                window in XSCREENSAVER_WINDOW; what it does there is its business)
 *   Colours      for both clocks (the analog's face takes the Cards colour, its marks and hands the
 *                Digits'), always the theme in use: Background (the theme's, or the
 *                desktop), Cards (surface, or one of the theme's three colours, the icons' ones),
 *                Digits (automatic: whichever stands out best on the card)
 *   Preview      slynxsaver itself, small, in a window of its own inside the page: the choices as
 *                they are now, before Apply (they're passed to it). Not for a command
 *
 * Only the rows of the kind chosen show. No explanations on the page: short texts or none.
 * The preview is a child window of slynxsys's, slynxsaver in it run with sx_run_async; a timer
 * keeps it on its place while the page scrolls and hides it while it isn't wholly in sight. It sits
 * in the right column, so no dropdown's list goes under it. */
#include "../sys.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const KINDS[] = { "clock", "analog", "logo", "pictures", "fortune", "command" };
static const char *const KIND_NAMES[] = { N_("The slynx clock"), N_("An analog clock"), N_("The slynx logo"),
                                          N_("Pictures"), N_("Fortunes"), N_("A command") };
static const char *const BGS[] = { "theme", "desktop" };
static const char *const BG_NAMES[] = { N_("The theme's background"), N_("The desktop") };
static const char *const CARDS[] = { "surface", "1", "2", "3" };
static const char *const CARD_NAMES[] = { N_("Surface"), N_("Colour 1"), N_("Colour 2"), N_("Colour 3") };
static const char *const DIGITS[] = { "auto", "text", "background", "1", "2", "3" };
static const char *const DIGIT_NAMES[] = { N_("Automatic"), N_("Text"), N_("Background"), N_("Colour 1"),
                                           N_("Colour 2"), N_("Colour 3") };
static const char *const EVERY[] = { "10", "30", "60", "300" };
static const char *const EVERY_NAMES[] = { N_("10 s"), N_("30 s"), N_("1 min"), N_("5 min") };

/* ---- the preview: a child window slynxsaver draws into ---- */
typedef struct {
    SxWidget base;
    Window child;
    int shown, cx, cy, cw, ch;          /* where the child is now (shown: mapped) */
    pid_t pid;                          /* sx_run_async's group */
    int timer;
} Preview;

static struct {
    SysForm *form;
    unsigned token;
    Preview *pv;
} S;

enum { G_PICTURES = 1, G_FORTUNE, G_COMMAND, G_COLOURS };   /* rows shown only for their kind */

static void pv_paint(SxWidget *w, SxCanvas *c)
{
    sx_rrect(c, &w->win->app->theme.surface, w->x, w->y, w->w, w->h, sx_pt(w->win->app, 3));   /* under it */
}

static void pv_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 240);
    *height = sx_pt(w->win->app, 135);
}

static void pv_stop(Preview *p)
{
    if (p->pid > 0)
        kill(-p->pid, SIGTERM);         /* sx_run_async reaps it */
    p->pid = 0;
}

static void pv_destroy(SxWidget *w)
{
    Preview *p = (Preview *) w;
    if (p->timer)
        sx_after_cancel(w->win->app, p->timer);
    pv_stop(p);
    if (p->child)
        XDestroyWindow(w->win->app->dpy, p->child);
    if (S.pv == p)
        S.pv = NULL;
}

static const SxClass PREVIEW = { .name = "saver-preview", .paint = pv_paint, .size = pv_size, .destroy = pv_destroy };

static const char *now_or(const char *key, const char *dflt)
{
    const char *v = sx_setting_get("saver", key);
    return v && *v ? v : dflt;
}

/* slynxsaver's arguments for the page's choices as they are now: into id's window, or full screen */
static int saver_args(char *argv[], char store[][1024], const char *id)
{
    int n = 0, k = 0;
    argv[n++] = "slynxsaver";
    if (id) {
        argv[n++] = "--window-id";
        argv[n++] = (char *) id;
    }
    static const char *const KEYS[][3] = { { "--mode", "kind", "clock" }, { "--background", "background", "theme" },
                                           { "--cards", "cards", "surface" }, { "--digits", "digits", "auto" },
                                           { "--folder", "folder", "" }, { "--every", "every", "30" } };
    for (int i = 0; i < 6; i++) {
        snprintf(store[k], 1024, "%s", now_or(KEYS[i][1], KEYS[i][2]));
        if (!*store[k])
            continue;
        argv[n++] = (char *) KEYS[i][0];
        argv[n++] = store[k++];
    }
    argv[n] = NULL;
    return n;
}

/* slynxsaver again, with the choices as they are on the page now */
static void pv_start(Preview *p)
{
    pv_stop(p);
    if (!p->child || !strcmp(now_or("kind", "clock"), "command"))
        return;
    char id[32], store[6][1024], *argv[16];
    snprintf(id, sizeof id, "0x%lx", (unsigned long) p->child);
    saver_args(argv, store, id);
    pid_t pid = sx_run_async(p->base.win->app, argv, NULL, NULL, SX_RUN_QUIET, NULL, NULL);
    p->pid = pid > 0 ? pid : 0;
    XClearWindow(p->base.win->app->dpy, p->child);
}

/* keep the child on the widget's place; hidden while the page doesn't show all of it */
static void pv_follow(SxApp *a, void *data)
{
    Preview *p = data;
    p->timer = 0;
    if (!sys_form_is(S.form, S.token) || S.pv != p)
        return;
    SxWidget *w = &p->base;
    int in = w->visible && w->w > 0 && w->h > 0;
    if (in && w->scroll)
        in = w->y >= w->scroll->y && w->y + w->h <= w->scroll->y + w->scroll->h;
    if (in && (w->x != p->cx || w->y != p->cy || w->w != p->cw || w->h != p->ch)) {
        int resized = w->w != p->cw || w->h != p->ch;
        XMoveResizeWindow(a->dpy, p->child, w->x, w->y, (unsigned) w->w, (unsigned) w->h);
        p->cx = w->x, p->cy = w->y, p->cw = w->w, p->ch = w->h;
        if (resized && !p->pid)
            pv_start(p);
    }
    if (in != p->shown) {
        if (in)
            XMapRaised(a->dpy, p->child);
        else
            XUnmapWindow(a->dpy, p->child);
        p->shown = in;
    }
    XFlush(a->dpy);
    p->timer = sx_after(a, 50, pv_follow, p);
}

static Preview *pv_new(SxWindow *win)
{
    Preview *p = calloc(1, sizeof *p);
    p->base.cls = &PREVIEW;
    p->base.visible = 1;
    sx_window_add(win, &p->base);
    SxApp *a = win->app;
    /* the screen's own visual and depth, also in a see-through (32-bit) slynxsys: slynxsaver draws
     * as any program does */
    XSetWindowAttributes at = { .background_pixel = BlackPixel(a->dpy, a->screen), .border_pixel = 0,
                                .colormap = DefaultColormap(a->dpy, a->screen) };
    p->child = XCreateWindow(a->dpy, win->win, 0, 0, 1, 1, 0, DefaultDepth(a->dpy, a->screen), InputOutput,
                             DefaultVisual(a->dpy, a->screen), CWBackPixel | CWBorderPixel | CWColormap, &at);
    p->timer = sx_after(a, 50, pv_follow, p);
    return p;
}

/* ---- the page ---- */
/* only the rows of the kind chosen */
static void grey(void)
{
    const char *kind = now_or("kind", "clock");
    form_show_group(S.form, G_PICTURES, !strcmp(kind, "pictures"));
    form_show_group(S.form, G_FORTUNE, !strcmp(kind, "fortune"));
    form_show_group(S.form, G_COMMAND, !strcmp(kind, "command"));
    form_show_group(S.form, G_COLOURS, !strcmp(kind, "clock") || !strcmp(kind, "analog"));
}

static void on_set(SysForm *f, const char *var)
{
    (void) f; (void) var;
    grey();
    if (S.pv)
        pv_start(S.pv);                 /* the choice as it is now, before Apply */
}

static void test_now(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!strcmp(now_or("kind", "clock"), "command")) {
        char cmd[2048];
        snprintf(cmd, sizeof cmd, "%s", now_or("command", ""));
        if (!*cmd)
            return;
        char *argv[] = { "slynxsaver", "--command", cmd, NULL };
        sx_spawn(argv, NULL);
        return;
    }
    char store[6][1024], *argv[16];
    saver_args(argv, store, NULL);
    sx_spawn(argv, NULL);
}

static void to_power(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("system/power");             /* where the minutes are */
}

static void to_lock(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("desktop/programs/slynxlock");   /* where the fortunes are set */
}

static void load(SysForm *f)
{
    form_theme_load(f);
    grey();
    if (S.pv)
        pv_start(S.pv);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    S.form = f;
    S.token = form_token(f);
    S.pv = NULL;
    form_theme_on_set(f, on_set);
    form_heading(f, N_("Screensaver"));
    form_start_yourself(f);
    SxWidget *line[2];
    line[0] = sx_button_new(win, _("Test now"), SX_BUTTON_NORMAL);
    sx_widget_on_change(line[0], test_now, NULL);
    line[1] = sx_button_new(win, _("Power…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(line[1], to_power, NULL);
    form_line_left(f, line, 2);
    form_setting_dropdown(f, N_("Shows"), "saver", "kind", KINDS, KIND_NAMES, 6, "clock");
    form_group(f, G_PICTURES);
    form_setting_path(f, N_("Folder"), "saver", "folder", N_("e.g. ~/Pictures"), "", 0);
    form_setting_steps(f, N_("A new one every"), "saver", "every", EVERY, EVERY_NAMES, 4, "30");
    form_group(f, G_FORTUNE);
    SxWidget *lock = sx_button_new(win, _("slynxlock…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(lock, to_lock, NULL);
    form_row(f, N_("Fortunes from"), lock);
    form_group(f, G_COMMAND);
    form_setting_text(f, N_("Command"), "saver", "command", N_("e.g. gluqlo"), "");
    form_group(f, G_COLOURS);
    form_heading(f, N_("Colours of the clock"));
    form_setting_dropdown(f, N_("Background"), "saver", "background", BGS, BG_NAMES, 2, "theme");
    form_setting_dropdown(f, N_("Cards"), "saver", "cards", CARDS, CARD_NAMES, 4, "surface");
    form_setting_dropdown(f, N_("Digits"), "saver", "digits", DIGITS, DIGIT_NAMES, 6, "auto");
    form_group(f, 0);
    form_column(f, 1);                  /* the preview on the right: no list drops under it */
    form_heading(f, N_("Preview"));
    S.pv = pv_new(win);
    form_wide(f, &S.pv->base);
    grey();
}

const SysPage page_saver = {
    .area = N_("Desktop"), .name = N_("slynxsaver"), .id = "desktop/programs/slynxsaver",
    .words = "slynxsaver screensaver screen saver clock flip fliqlo gluqlo xscreensaver idle away "
             "time digits cards colours power logo pictures photos slideshow gallery fortune quotes",
    .about = "The screensaver: the slynx flip clock, the slynx logo, pictures, fortunes or a command.",
    .build = build, .load = load, .apply = form_theme_apply,
};
