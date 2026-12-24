/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Appearance: how everything looks.
 *
 * Theme: worked out from your colour and its harmony; any colour can then be changed by hand.
 *   Automatic: dark or light, one colour and a colour harmony (theme-tone, theme-base,
 *   theme-harmony); libslynx works out every colour from them (sx_palette_make: tinted greys,
 *   contrast checked, the harmony's hues for focus and the desktop), live.
 *   Custom: every colour by its role, as you set it. Going from Automatic to Custom keeps the
 *   worked-out colours, so you can fine-tune from there.
 * Both: the desktop as one colour or a gradient and its direction, corners and borders, the scale.
 * The preview shows the theme as it is now (and so does this whole window).
 *
 * Two tabs: Theme (all of the above, and Save as theme) and Saved themes: yours from
 * ~/.config/slynx/themes and the ones that come with slynx, each shown small, to use or (yours)
 * to delete. */
#define _GNU_SOURCE                     /* nftw */
#include "../../bridges/bridges.h"
#include "../sys.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <ftw.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { G_ONE = 1, G_VERT = 2, G_CUSTOM = 3, G_COLOURS = 4, G_DATES = 5, G_MONS = 6, G_INFO = 7, G_PIC = 8, G_SHOW = 9,
       G_EVERY = 10, G_ALL = 11, G_MON_EVERY = 20 };   /* G_ALL: the wallpaper for all monitors (gone per monitor);
                                                          G_MON_EVERY + i: monitor i's interval */   /* G_PIC, G_SHOW: the wallpaper's picture or slideshow; G_EVERY: how often it changes */   /* the desktop: one colour, or from → to; custom icons; a picture per monitor */
/* Themes: the saved ones, Use / Edit / Delete / New; Edit: the one being changed, saved there;
 * Fonts and Screen: Apply at the bottom, as every page */
enum { TAB_SAVED = 1, TAB_THEME = 2, TAB_FONTS = 3, TAB_SCREEN = 4, TAB_WORKSPACES = 5, TAB_TOUCH = 6, TAB_LANGUAGE = 7 };
static int TAB = TAB_SAVED;            /* stays when the page is built again (after Use, Delete) */
static SxWidget *TABS;
static SysForm *FORM;
static unsigned FORM_TOKEN;     /* form_token: still this page? (sys_form_is) */
static SxWidget *PREVIEW;
static SxWidget *BG_RADIO[3];           /* the desktop: A, A → B, A → B → A */
static SxWidget *ANGLE;                 /* the gradient's angle, 0 … 359° (desktop-direction) */
static SxWidget *ICON_RADIO[3];         /* slynx only / slynx with backup / custom */
static SxWidget *COLOURS_FOLD;          /* ▸ Colours: the window colours, closed unless opened */
static SxWidget *INFO_FOLD;             /* ▸ Theme info: made by, about; closed unless opened */
static SxWidget *ICON_PICK, *ICON_PATH;  /* custom: which icon theme; an archive to add */
static void show_icons(SysForm *f);
static SxWidget *WHEEL;                /* the harmony's three colours, on the colour wheel */

/* a wallpaper per monitor: this computer's, not the theme's: ~/.config/slynx/wm, saved at once
 * (monitor-pictures; by the output's name, so a monitor keeps its own when another is plugged in or
 * out: monitor-NAME-wallpaper none | picture | slideshow, monitor-NAME-picture, monitor-NAME-slideshow) */
#define MON_MAX 8
static struct {
    int n, choosing;
    char name[MON_MAX][32];
    SxWidget *own, *radio[MON_MAX][3], *choose[MON_MAX], *pic[MON_MAX];
    SxWidget *every[MON_MAX], *strength[MON_MAX], *tint[MON_MAX];   /* each its own, as the one for all has them */
} MONS;

/* how often a slideshow changes: the one for all, and each monitor's own */
static const char *const WALL_MIN[] = { "5", "15", "30", "60", "1440" },
                         *const WALL_MIN_N[] = { N_("every 5 minutes"), N_("every 15 minutes"), N_("every 30 minutes"),
                                                 N_("every hour"), N_("every day") };

/* the wallpaper for all monitors: None (no picture), Picture (the theme's desktop-picture) or
 * Slideshow (a folder's pictures: wallpaper = slideshow, slideshow-folder in ~/.config/slynx/wm,
 * slynx-wm changes them every slideshow-minutes; the folder is yours, not the theme's) */
static SxWidget *WALL_RADIO[3];
static int WALL_MODE;                   /* 0 none, 1 picture, 2 slideshow: as shown */

static int wall_mode_now(void)
{
    const char *w = sx_setting_get("wm", "wallpaper"), *p = sx_theme_get("desktop-picture");
    return w && !strcmp(w, "slideshow") ? 2 : p && *p ? 1 : 0;
}

/* the wallpaper for all as last saved (the page built, Apply): what a monitor starts with when Per monitor goes on,
 * and what the at-once saves of ~/.config/slynx/wm write for it. A choice for all not applied yet stays in the form,
 * for Apply. */
static const struct { int theme; const char *key; } WALL_KEYS[] = {
    { 0, "wallpaper" }, { 0, "slideshow-folder" }, { 0, "slideshow-minutes" },     /* the wm's (first) */
    { 1, "desktop-picture" }, { 1, "desktop-picture-strength" }, { 1, "desktop-picture-tint" },
};
enum { WALL_WM_KEYS = 3, WALL_N_KEYS = 6 };
static char *WALL_SAVED[WALL_N_KEYS];   /* NULL: not set */

static void wall_remember(void)
{
    for (int k = 0; k < WALL_N_KEYS; k++) {
        const char *v = WALL_KEYS[k].theme ? sx_theme_get(WALL_KEYS[k].key) : sx_setting_get("wm", WALL_KEYS[k].key);
        free(WALL_SAVED[k]);
        WALL_SAVED[k] = v ? strdup(v) : NULL;
    }
}

static const char *wall_saved(const char *key)
{
    for (int k = 0; k < WALL_N_KEYS; k++)
        if (!strcmp(WALL_KEYS[k].key, key))
            return WALL_SAVED[k];
    return NULL;
}

/* ~/.config/slynx/wm written now (a monitor's own, the switches saved at once): the keys for all as saved, the
 * ones not applied kept in memory */
static int wm_save_now(SxApp *a)
{
    char *now[WALL_WM_KEYS];
    for (int k = 0; k < WALL_WM_KEYS; k++) {
        const char *v = sx_setting_get("wm", WALL_KEYS[k].key);
        now[k] = v ? strdup(v) : NULL;
        if (WALL_SAVED[k])
            sx_setting_put("wm", WALL_KEYS[k].key, WALL_SAVED[k]);
        else
            sx_setting_remove("wm", WALL_KEYS[k].key);
    }
    int ok = sx_settings_save(a, "wm");
    for (int k = 0; k < WALL_WM_KEYS; k++) {
        if (now[k])
            sx_setting_put("wm", WALL_KEYS[k].key, now[k]);
        else
            sx_setting_remove("wm", WALL_KEYS[k].key);
        free(now[k]);
    }
    return ok;
}

static int mon_mode(int i);

/* what shows: the picture's row, the folder's, how often (also for a monitor's own slideshow) */
static void wall_show(SysForm *f)
{
    for (int k = 0; k < 3; k++)
        if (WALL_RADIO[k])
            sx_check_set(WALL_RADIO[k], k == WALL_MODE);
    int own = MONS.own && sx_check_get(MONS.own);     /* per monitor: the one for all is gone */
    form_show_group(f, G_ALL, !own);
    form_show_group(f, G_PIC, !own && WALL_MODE == 1);
    form_show_group(f, G_SHOW, !own && WALL_MODE == 2);
    form_show_group(f, G_EVERY, !own && WALL_MODE == 2);
    for (int i = 0; i < MONS.n; i++)
        form_show_group(f, G_MON_EVERY + i, own && mon_mode(i) == 2);
}

static int is_auto(void)
{
    const char *m = sx_theme_get("theme-mode");
    return m && !strcmp(m, "auto");
}

/* the desktop's colours as its background is: one, top and bottom, or left and right */
static void show_mode(SysForm *f)
{
    const char *m = sx_theme_get("desktop-mode");
    int grad = m && !strcmp(m, "gradient");
    form_show_group(f, G_ONE, !grad);
    form_show_group(f, G_VERT, grad);       /* from → to, its angle, there and back */
    const char *mv = sx_theme_get("desktop-mirror");
    int on = !grad ? 0 : mv && !strcmp(mv, "on") ? 2 : 1;
    for (int i = 0; i < 3; i++)
        if (BG_RADIO[i])
            sx_check_set(BG_RADIO[i], i == on);
    if (ANGLE)                              /* vertical, horizontal, or degrees: as degrees */
        sx_slider_set(ANGLE, (int) (sx_gradient_angle(sx_theme_get("desktop-direction")) + .5) % 360);
    show_icons(f);
    form_show_group(f, G_COLOURS, COLOURS_FOLD && sx_check_get(COLOURS_FOLD));
    form_show_group(f, G_INFO, INFO_FOLD && sx_check_get(INFO_FOLD));
    form_show_group(f, G_MONS, MONS.own && sx_check_get(MONS.own));
    WALL_MODE = wall_mode_now();
    wall_show(f);
}

/* ---- your own colours: set by hand, they stay when your colour, the harmony, the wheel or the tint
 * change (theme-own lists them); Dark ↔ Light starts over, ↺ by Colours with those under it ---- */
static const char *const OWN_ROLES[] = { "background", "background-dark", "surface", "foreground", "dim",
                                         "danger", "ok", "desktop", "desktop-to" };

static int own_has(const char *var)
{
    const char *own = sx_theme_get("theme-own");
    size_t n = strlen(var);
    for (const char *s = own ? own : ""; *s;) {
        s += strspn(s, " ");
        size_t k = strcspn(s, " ");
        if (k == n && !strncmp(s, var, n))
            return 1;
        s += k;
    }
    return 0;
}

static void own_add(SxApp *a, const char *var)
{
    if (own_has(var))
        return;
    const char *own = sx_theme_get("theme-own");
    char list[256];
    if (own && *own)
        snprintf(list, sizeof list, "%s %s", own, var);
    else
        snprintf(list, sizeof list, "%s", var);
    sx_theme_set(a, "theme-own", list);
}

static void work_out(SysForm *f, int set_theme);

static void own_remove(SxApp *a, const char *var)
{
    const char *own = sx_theme_get("theme-own");
    char list[256] = "", word[64];
    for (const char *p = own ? own : ""; *p;) {
        p += strspn(p, " ");
        size_t k = strcspn(p, " ");
        if (k && k < sizeof word) {
            snprintf(word, sizeof word, "%.*s", (int) k, p);
            if (strcmp(word, var))
                snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", *list ? " " : "", word);
        }
        p += k;
    }
    sx_theme_set(a, "theme-own", list);
}

static int palette_now(SxPalette *p);

/* ↺ by the desktop's colours: the theme's gradient again (nothing else changes) */
static void desktop_reset(SxWidget *w, void *data)
{
    (void) data;
    SxApp *a = w->win->app;
    SxPalette p;
    own_remove(a, "desktop");
    own_remove(a, "desktop-to");
    if (palette_now(&p)) {
        sx_theme_set(a, "desktop", p.desktop);
        sx_theme_set(a, "desktop-to", p.desktop_to);
    }
    form_theme_refresh(FORM);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

/* the icons' fields show what they're drawn in; following the theme, they change with it */
static void icons_follow(SxApp *a)
{
    const char *m = sx_theme_get("icon-colors");
    if (m && !strcmp(m, "own"))
        return;
    char c[2][8];
    sx_icon_colors(a, c);
    sx_theme_put("icon-color", c[0]);
    sx_theme_put("icon-color-to", c[1]);
}

/* ↺ by the icons' colours: the theme's again */
static void icons_reset(SxWidget *w, void *data)
{
    (void) data;
    SxApp *a = w->win->app;
    sx_theme_set(a, "icon-colors", "theme");
    icons_follow(a);
    sx_theme_apply_now(a);
    form_theme_refresh(FORM);
}

/* ↺ by Colours: only the colours in that fold worked out again. The desktop (it has a ↺ of its own), your
 * colour and the accents stay */
static void own_reset_windows(SxWidget *w, void *data)
{
    (void) data;
    SxApp *a = w->win->app;
    static const char *const WINDOWS[] = { "background", "background-dark", "surface", "foreground", "dim", "danger", "ok" };
    for (size_t i = 0; i < sizeof WINDOWS / sizeof WINDOWS[0]; i++)
        own_remove(a, WINDOWS[i]);
    sx_theme_set(a, "selection", "$accent");
    char accent[64] = "", focus[64] = "";
    if (!is_auto()) {                   /* a theme made by hand: what isn't in the fold was never worked out */
        own_add(a, "desktop");
        own_add(a, "desktop-to");
        snprintf(accent, sizeof accent, "%s", sx_theme_get("accent"));
        snprintf(focus, sizeof focus, "%s", sx_theme_get("focus"));
    }
    sx_theme_set(a, "theme-mode", "auto");
    work_out(FORM, 1);
    if (*accent) {
        sx_theme_put("accent", accent);
        sx_theme_put("focus", focus);
        sx_theme_apply_now(a);
        icons_follow(a);
        form_theme_refresh(FORM);
    }
}

static void on_info_fold(SxWidget *w, void *data)
{
    (void) data;
    form_show_group(FORM, G_INFO, sx_check_get(w));
    sx_window_relayout(w->win);
}

static void on_colours_fold(SxWidget *w, void *data)
{
    (void) data;
    form_show_group(FORM, G_COLOURS, sx_check_get(w));
    sx_window_relayout(w->win);
}

/* the gradient's angle (desktop-direction in degrees: 0 up, 90 right, 180 down) */
static void angle_to(SxApp *a, int deg)
{
    char v[8];
    snprintf(v, sizeof v, "%d", deg);
    sx_theme_set(a, "desktop-direction", v);
    form_changed(FORM);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

static void on_angle(SxWidget *w, void *data)
{
    (void) data;
    angle_to(w->win->app, sx_slider_get(w));
}

/* A, A → B, A → B → A: desktop-mode and desktop-mirror in one choice */
static void on_bg(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    int i = (int) (intptr_t) data;
    SxApp *a = w->win->app;
    sx_theme_set(a, "desktop-mode", i ? "gradient" : "color");
    if (i)
        sx_theme_set(a, "desktop-mirror", i == 2 ? "on" : "off");
    show_mode(FORM);
    form_changed(FORM);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

/* Choose… for the wallpaper: millerSX picks it (--choose file, starting where the picture is now,
 * else ~/Pictures, else home); the path goes into the theme like any value, saved with Apply */
static int CHOOSING;

static void picture_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) d;
    CHOOSING = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path || !sys_form_is(FORM, FORM_TOKEN) || TAB != TAB_THEME)
        return;
    if (!sx_pic_is_picture(path)) {
        sys_status(_("That isn't a picture slynx reads (PNG, JPEG, WebP, SVG)."));
        return;
    }
    if (sx_path_on_network(path)) {
        sys_status(_("That picture is on a server: copy it to this machine first."));
        return;
    }
    char value[1100];
    sx_wallpaper_value(path, value, sizeof value);  /* from a wallpapers folder: its name only */
    sx_theme_set(a, "desktop-picture", value);
    sx_setting_remove("wm", "wallpaper");
    WALL_MODE = 1;
    wall_show(FORM);
    form_theme_refresh(FORM);
    form_changed(FORM);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

static void choose_picture(SxWidget *w, void *data)
{
    (void) data;
    if (CHOOSING)
        return;
    /* your wallpapers folder when there is one, else slynx's (slynx.svg); from there anywhere else */
    char start[1024];
    struct stat st;
    sx_user_wallpapers_dir(start, sizeof start);
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        sx_wallpapers_dir(start, sizeof start);
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, picture_chosen, NULL) >= 0)
        CHOOSING = 1;
}

/* the slideshow's folder (for all: slot -1, saved with Apply; a monitor's: saved at once) */
static void mon_saved(SxApp *a);
static void mon_show(int i);
static void show_folder_chosen(SxApp *a, int code, const char *out, void *data)
{
    int i = (int) (intptr_t) data;
    CHOOSING = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!sys_form_is(FORM, FORM_TOKEN) || TAB != TAB_THEME)
        return;
    if (*path && sx_path_on_network(path)) {
        sys_status(_("That folder is on a server: copy the pictures to this machine first."));
        *path = 0;
    }
    if (i < 0) {
        if (*path)
            sx_setting_put("wm", "slideshow-folder", path);
        else if (!sx_setting_get("wm", "slideshow-folder") || !*sx_setting_get("wm", "slideshow-folder"))
            sx_setting_remove("wm", "wallpaper");   /* none chosen: as it was */
        WALL_MODE = wall_mode_now();
        form_theme_refresh(FORM);
        form_changed(FORM);
    } else if (i < MONS.n && *path) {
        char key[64];
        snprintf(key, sizeof key, "monitor-%s-slideshow", MONS.name[i]);
        sx_setting_put("wm", key, path);
        mon_saved(a);
    }
    if (i >= 0 && i < MONS.n)
        mon_show(i);
    wall_show(FORM);
    sx_window_relayout(form_window(FORM));
}

static void choose_show_folder(SxApp *app, int i)
{
    if (CHOOSING)
        return;
    char start[1024], key[64];
    snprintf(key, sizeof key, "monitor-%s-slideshow", i >= 0 && i < MONS.n ? MONS.name[i] : "");
    const char *now = sx_setting_get("wm", i < 0 ? "slideshow-folder" : key), *home = getenv("HOME");
    if (now && *now)
        snprintf(start, sizeof start, "%s", now);
    else
        snprintf(start, sizeof start, "%s/Pictures", home ? home : "");
    char *argv[] = { "millersx", "--choose", "folder", start, NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, show_folder_chosen, (void *) (intptr_t) i) >= 0)
        CHOOSING = 1;
}

static void on_show_folder(SxWidget *w, void *data)
{
    (void) data;
    choose_show_folder(w->win->app, -1);
}

/* None, Picture, Slideshow for all monitors; saved with Apply like the rest */
static void on_wall(SxWidget *w, void *data)
{
    int k = (int) (intptr_t) data;
    if (!sx_check_get(w) || k == WALL_MODE)
        return;
    SxApp *a = w->win->app;
    WALL_MODE = k;
    if (k == 0) {
        sx_theme_set(a, "desktop-picture", "");     /* the file stays where it is */
        sx_setting_remove("wm", "wallpaper");
    } else if (k == 1) {
        sx_setting_remove("wm", "wallpaper");
        const char *p = sx_theme_get("desktop-picture");
        if (!p || !*p)
            choose_picture(w, NULL);
    } else {
        sx_setting_put("wm", "wallpaper", "slideshow");
        const char *f = sx_setting_get("wm", "slideshow-folder");
        if (!f || !*f)
            choose_show_folder(a, -1);
    }
    form_theme_refresh(FORM);
    form_changed(FORM);
    wall_show(FORM);
    sx_window_relayout(w->win);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

/* ---- a picture per monitor ---- */
static void mon_key(int i, char *key, size_t n)
{
    snprintf(key, n, "monitor-%s-picture", MONS.name[i]);
}

/* a monitor's own monitor-NAME-key */
static const char *mon_get(int i, const char *key)
{
    char k[64];
    snprintf(k, sizeof k, "monitor-%s-%s", MONS.name[i], key);
    return sx_setting_get("wm", k);
}

static void mon_put(int i, const char *key, const char *v)
{
    char k[64];
    snprintf(k, sizeof k, "monitor-%s-%s", MONS.name[i], key);
    sx_setting_put("wm", k, v);
}

/* how strong, in the theme's colours, how often: what a monitor hasn't got yet it takes from the one
 * for all, as it is saved */
static void mon_fill(int i)
{
    const char *sv = wall_saved("desktop-picture-strength"), *tv = wall_saved("desktop-picture-tint"),
               *mv = wall_saved("slideshow-minutes");
    const char *had = mon_get(i, "strength");
    if (!had || !*had)
        mon_put(i, "strength", sv && *sv ? sv : "100");
    had = mon_get(i, "tint");
    if (!had || !*had)
        mon_put(i, "tint", tv && (!strcmp(tv, "on") || !strcmp(tv, "yes") || !strcmp(tv, "true")) ? "on" : "off");
    had = mon_get(i, "minutes");
    if (!had || !*had)
        mon_put(i, "minutes", mv && *mv ? mv : "30");
}

/* a monitor's own: 0 none, 1 its picture, 2 its slideshow (no mode kept: a picture if it has one) */
static int mon_mode(int i)
{
    char key[64];
    snprintf(key, sizeof key, "monitor-%s-wallpaper", MONS.name[i]);
    const char *m = sx_setting_get("wm", key);
    if (m && !strcmp(m, "slideshow"))
        return 2;
    if (m && !strcmp(m, "none"))
        return 0;
    mon_key(i, key, sizeof key);
    const char *v = sx_setting_get("wm", key);
    return v && *v ? 1 : 0;
}

static void mon_show(int i)
{
    int k = mon_mode(i);
    for (int r = 0; r < 3; r++)
        sx_check_set(MONS.radio[i][r], r == k);
    char key[64];
    if (k == 2)
        snprintf(key, sizeof key, "monitor-%s-slideshow", MONS.name[i]);
    else
        mon_key(i, key, sizeof key);
    const char *v = k ? sx_setting_get("wm", key) : NULL;
    const char *b = v ? strrchr(v, '/') : NULL;
    sx_label_set(MONS.pic[i], v && *v ? (b && b[1] ? b + 1 : v) : "");
    sx_widget_show(MONS.choose[i], k != 0);
    const char *m = mon_get(i, "minutes");
    int sel = 2;
    for (int j = 0; j < 5; j++)
        if (m && !strcmp(m, WALL_MIN[j]))
            sel = j;
    if (MONS.every[i])
        sx_dropdown_set(MONS.every[i], sel);
    const char *st = mon_get(i, "strength");
    if (MONS.strength[i])
        sx_slider_set(MONS.strength[i], st && *st ? atoi(st) : 100);
    const char *t = mon_get(i, "tint");
    if (MONS.tint[i])
        sx_check_set(MONS.tint[i], t && !strcmp(t, "on"));
}

static void mon_saved(SxApp *a)
{
    sys_status(wm_save_now(a) ? _("Saved: the window manager changes now.")
                              : _("Couldn't write ~/.config/slynx/wm."));
}

static void mon_save(SxApp *a, int i, const char *path)
{
    char key[64];
    mon_key(i, key, sizeof key);
    if (path && *path)
        sx_setting_put("wm", key, path);
    else
        sx_setting_remove("wm", key);
    mon_saved(a);
    mon_show(i);
}

static void mon_chosen(SxApp *a, int code, const char *out, void *data)
{
    int i = (int) (intptr_t) data;
    MONS.choosing = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path || !sys_form_is(FORM, FORM_TOKEN) || TAB != TAB_THEME || i >= MONS.n)
        return;
    if (!sx_pic_is_picture(path)) {
        sys_status(_("That isn't a picture slynx reads (PNG, JPEG, WebP, SVG)."));
        return;
    }
    if (sx_path_on_network(path)) {
        sys_status(_("That picture is on a server: copy it to this machine first."));
        return;
    }
    mon_save(a, i, path);
}

static void on_mon_choose(SxWidget *w, void *data)
{
    int i = (int) (intptr_t) data;
    if (i < MONS.n && mon_mode(i) == 2) {     /* its slideshow: a folder */
        choose_show_folder(w->win->app, i);
        return;
    }
    if (MONS.choosing)
        return;
    char start[1024];                   /* slynx's wallpapers folder; from there anywhere else */
    sx_wallpapers_dir(start, sizeof start);
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, mon_chosen, data) >= 0)
        MONS.choosing = 1;
}

/* None, Picture, Slideshow for one monitor: saved at once; a picture or a folder asked for if it has none */
static void on_mon_mode(SxWidget *w, void *data)
{
    int i = (int) (intptr_t) data / 3, k = (int) (intptr_t) data % 3;
    if (!sx_check_get(w) || i >= MONS.n || k == mon_mode(i))
        return;
    static const char *const M[] = { "none", "picture", "slideshow" };
    char key[64];
    snprintf(key, sizeof key, "monitor-%s-wallpaper", MONS.name[i]);
    sx_setting_put("wm", key, M[k]);
    mon_saved(w->win->app);
    mon_show(i);
    wall_show(FORM);
    sx_window_relayout(w->win);
    const char *have = NULL;
    if (k == 1) {
        mon_key(i, key, sizeof key);
        have = sx_setting_get("wm", key);
    } else if (k == 2) {
        snprintf(key, sizeof key, "monitor-%s-slideshow", MONS.name[i]);
        have = sx_setting_get("wm", key);
    }
    if (k && !(have && *have))
        on_mon_choose(w, (void *) (intptr_t) i);
}

/* the switch: on, each monitor its own (those not chosen: the theme's); off, the theme's on all,
 * the chosen ones kept for next time */
static void on_mon_own(SxWidget *w, void *data)
{
    (void) data;
    int on = sx_check_get(w);
    if (on) {
        sx_setting_put("wm", "monitor-pictures", "on");
        /* a monitor that has nothing of its own yet starts as all of them are now (as saved) */
        const char *pic = wall_saved("desktop-picture"), *folder = wall_saved("slideshow-folder"),
                   *wall = wall_saved("wallpaper");
        int mode = wall && !strcmp(wall, "slideshow") ? 2 : pic && *pic ? 1 : 0;
        for (int i = 0; i < MONS.n; i++) {
            mon_fill(i);
            char key[64];
            snprintf(key, sizeof key, "monitor-%s-wallpaper", MONS.name[i]);
            const char *had = sx_setting_get("wm", key);
            if (had && *had)
                continue;
            /* a picture or a folder of its own already (chosen before, or from older slynx): kept, its
             * None / Picture / Slideshow written so nothing is left unsaid */
            char pk[64], sk[64];
            mon_key(i, pk, sizeof pk);
            snprintf(sk, sizeof sk, "monitor-%s-slideshow", MONS.name[i]);
            const char *own_pic = sx_setting_get("wm", pk), *own_dir = sx_setting_get("wm", sk);
            if ((own_pic && *own_pic) || (own_dir && *own_dir)) {
                sx_setting_put("wm", key, own_pic && *own_pic ? "picture" : "slideshow");
                continue;
            }
            if (mode == 2 && folder && *folder) {
                sx_setting_put("wm", key, "slideshow");
                snprintf(key, sizeof key, "monitor-%s-slideshow", MONS.name[i]);
                sx_setting_put("wm", key, folder);
            } else if (mode == 1 && pic && *pic) {
                sx_setting_put("wm", key, "picture");
                char path[1024];
                sx_wallpaper_path(pic, path, sizeof path);
                mon_key(i, key, sizeof key);
                sx_setting_put("wm", key, path);
            } else {
                sx_setting_put("wm", key, "none");
            }
        }
    } else {
        sx_setting_remove("wm", "monitor-pictures");
    }
    mon_saved(w->win->app);
    for (int i = 0; on && i < MONS.n; i++)
        mon_show(i);
    form_show_group(FORM, G_MONS, on);
    wall_show(FORM);
    sx_window_relayout(w->win);
}

static void on_mon_every(SxWidget *w, void *data)
{
    int i = (int) (intptr_t) data, k = sx_dropdown_get(w);
    if (i >= MONS.n || k < 0 || k >= 5)
        return;
    mon_put(i, "minutes", WALL_MIN[k]);
    mon_saved(w->win->app);
}

static void on_mon_strength(SxWidget *w, void *data)
{
    int i = (int) (intptr_t) data;
    if (i >= MONS.n)
        return;
    char v[8];
    snprintf(v, sizeof v, "%d", sx_slider_get(w));
    mon_put(i, "strength", v);
    mon_saved(w->win->app);
}

static void on_mon_tint(SxWidget *w, void *data)
{
    int i = (int) (intptr_t) data;
    if (i >= MONS.n)
        return;
    mon_put(i, "tint", sx_check_get(w) ? "on" : "off");
    mon_saved(w->win->app);
}

/* the switch and a block per monitor, under the wallpaper for all: with two monitors or more, or
 * when it's on (to switch it off). On, each monitor has all of it its own: none, a picture or a
 * slideshow, how often, how strong, in the theme's colours */
static void build_monitors(SysForm *f, SxWindow *win)
{
    memset(&MONS, 0, sizeof MONS);
    int ev, er, n = 0;
    Display *dpy = win->app->dpy;
    XRRMonitorInfo *m = XRRQueryExtension(dpy, &ev, &er) ? XRRGetMonitors(dpy, DefaultRootWindow(dpy), True, &n) : NULL;
    int x[MON_MAX], y[MON_MAX];
    for (int i = 0; m && i < n && MONS.n < MON_MAX; i++) {
        char *nm = m[i].name ? XGetAtomName(dpy, m[i].name) : NULL;
        if (nm && *nm) {
            x[MONS.n] = m[i].x, y[MONS.n] = m[i].y;
            snprintf(MONS.name[MONS.n++], sizeof MONS.name[0], "%s", nm);
        }
        if (nm)
            XFree(nm);
    }
    if (m)
        XRRFreeMonitors(m);
    for (int i = 1; i < MONS.n; i++)    /* as they stand: left to right (then top to bottom) */
        for (int j = i; j > 0 && (x[j] < x[j - 1] || (x[j] == x[j - 1] && y[j] < y[j - 1])); j--) {
            int t = x[j];
            x[j] = x[j - 1], x[j - 1] = t;
            t = y[j], y[j] = y[j - 1], y[j - 1] = t;
            char nm[32];
            memcpy(nm, MONS.name[j], sizeof nm);
            memcpy(MONS.name[j], MONS.name[j - 1], sizeof nm);
            memcpy(MONS.name[j - 1], nm, sizeof nm);
        }
    int on = sx_setting_bool("wm", "monitor-pictures", 0);
    if (MONS.n < 2 && !on)
        return;
    if (on) {                           /* on from before these were each monitor's: what slynx-wm shows */
        for (int i = 0; i < MONS.n; i++)
            mon_fill(i);
        wm_save_now(win->app);
    }
    MONS.own = sx_check_new(win, _("Per monitor"), on);
    sx_widget_on_change(MONS.own, on_mon_own, NULL);
    form_line(f, NULL, &MONS.own, 1);
    form_group(f, G_MONS);
    for (int i = 0; i < MONS.n; i++) {
        char label[48];
        snprintf(label, sizeof label, "%d · %s", i + 1, MONS.name[i]);
        static const char *const WN[] = { N_("None"), N_("Picture"), N_("Slideshow") };
        for (int k = 0; k < 3; k++) {
            MONS.radio[i][k] = sx_radio_new(win, _(WN[k]), 150 + i, 0);
            sx_widget_on_change(MONS.radio[i][k], on_mon_mode, (void *) (intptr_t) (3 * i + k));
        }
        MONS.pic[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        MONS.choose[i] = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(MONS.choose[i], on_mon_choose, (void *) (intptr_t) i);
        SxWidget *line[5] = { MONS.radio[i][0], MONS.radio[i][1], MONS.radio[i][2], MONS.choose[i], MONS.pic[i] };
        form_line(f, label, line, 5);   /* the name last: the buttons line up */
        const char *every_n[5];
        for (int k = 0; k < 5; k++)
            every_n[k] = _(WALL_MIN_N[k]);
        MONS.every[i] = sx_dropdown_new(win, every_n, 5, 2);
        sx_widget_on_change(MONS.every[i], on_mon_every, (void *) (intptr_t) i);
        form_group(f, G_MON_EVERY + i);
        form_row(f, N_("Change"), MONS.every[i]);
        form_group(f, G_MONS);
        MONS.strength[i] = sx_slider_new(win, 0, 100, 100, "%");
        sx_widget_on_change(MONS.strength[i], on_mon_strength, (void *) (intptr_t) i);
        form_row(f, N_("Strength"), MONS.strength[i]);
        MONS.tint[i] = sx_check_new(win, _("In the theme's colours"), 0);
        sx_widget_on_change(MONS.tint[i], on_mon_tint, (void *) (intptr_t) i);
        form_line(f, NULL, &MONS.tint[i], 1);
        mon_show(i);
    }
    form_group(f, 0);
    form_show_group(f, G_MONS, on);
}

static void work_out(SysForm *f, int set_theme);
static SxWidget *HARMONY_OWN;           /* ↺ by your colour: everything worked out again from it */

static void own_reset(SxWidget *w, void *data)
{
    (void) data;
    sx_theme_set(w->win->app, "theme-color2", "");
    sx_theme_set(w->win->app, "theme-color3", "");
    work_out(FORM, 1);
}

/* a dot moved on the wheel (or made brighter or darker by its bar): yours is your colour, 2 and 3
 * become colours of their own */
static void on_wheel(SxWidget *w, void *data)
{
    (void) data;
    int which;
    char hex[8];
    if (!sx_wheel_moved(w, &which, hex))
        return;
    sx_theme_put(which == 0 ? "theme-base" : which == 1 ? "theme-color2" : "theme-color3", hex);
    sx_theme_put("theme-mode", "auto");
    work_out(FORM, 1);                      /* shows it all, once */
    form_changed(FORM);
}

/* Automatic: every colour from the one colour, the tone and the harmony */
/* the palette the theme's recipe gives now, on your own background if you set one */
static int palette_now(SxPalette *p)
{
    const char *tone = sx_theme_get("theme-tone"), *hv = sx_theme_get("theme-harmony");
    int harmony = 2;
    for (int i = 0; i < SX_N_HARMONIES; i++)
        if (hv && !strcmp(hv, SX_HARMONIES[i]))
            harmony = i;
    const char *tv = sx_theme_get("theme-tint");
    int tint = tv && tv[0] >= '1' && tv[0] <= '3' ? tv[0] - '1' : -1;
    const char *dv = sx_theme_get("theme-depth");
    const char *own[2] = { sx_theme_get("theme-color2"), sx_theme_get("theme-color3") };
    return sx_palette_make_on(sx_theme_get("theme-base"), own, tone && !strcmp(tone, "light"), harmony, tint,
                              dv ? atoi(dv) : 70, own_has("background") ? sx_theme_get("background") : NULL, p);
}

static void work_out(SysForm *f, int set_theme)
{
    const char *tone = sx_theme_get("theme-tone"), *hv = sx_theme_get("theme-harmony");
    int harmony = 2;
    for (int i = 0; i < SX_N_HARMONIES; i++)
        if (hv && !strcmp(hv, SX_HARMONIES[i]))
            harmony = i;
    const char *tv = sx_theme_get("theme-tint");
    int tint = tv && tv[0] >= '1' && tv[0] <= '3' ? tv[0] - '1' : -1;
    const char *dv = sx_theme_get("theme-depth");
    SxPalette p;
    const char *own[2] = { sx_theme_get("theme-color2"), sx_theme_get("theme-color3") };
    if (!sx_palette_make_on(sx_theme_get("theme-base"), own, tone && !strcmp(tone, "light"), harmony, tint,
                            dv ? atoi(dv) : 70, own_has("background") ? sx_theme_get("background") : NULL, &p))
        return;
    if (WHEEL)
        sx_wheel_set(WHEEL, (const char (*)[8]) p.colors);
    if (!set_theme)
        return;
    SxApp *a = form_window(f)->app;
    const struct { const char *var, *value; } SET[] = {
        { "background", p.background }, { "surface", p.surface }, { "background-dark", p.sidebar },
        { "border", p.surface }, { "foreground", p.foreground }, { "dim", p.dim }, { "disabled", p.dim },
        { "accent", p.accent }, { "focus", p.focus }, { "danger", p.danger }, { "ok", p.ok },
        { "desktop", p.desktop }, { "desktop-to", p.desktop_to },
    };
    for (size_t i = 0; i < sizeof SET / sizeof SET[0]; i++) {
        const char *v = SET[i].var;     /* lines follow fields, switched off follows quieter text */
        if (!own_has(!strcmp(v, "border") ? "surface" : !strcmp(v, "disabled") ? "dim" : v))
            sx_theme_put(v, SET[i].value);
    }
    sx_theme_apply_now(a);                  /* once, not for each of the 13 (the wheel drags smoothly) */
    icons_follow(a);                        /* the icons' fields: the theme's colours now (unless yours) */
    form_theme_refresh(f);          /* the Custom fields show it too, ready for fine-tuning */
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

/* No Automatic or Custom: your colour, the tone, the harmony and the tint work
 * every colour out again, except those set by hand: they're yours (theme-own) and stay, and
 * the accent and the text are made to stand out from your background. Dark ↔ Light starts all of
 * them over, so does ↺ by Colours. theme-mode only tells the icons whether the harmony's colours
 * still hold. Fields and
 * lines are one colour, quieter text and switched off too: the theme keeps both names (GTK, Qt
 * and slynx read them), set to the same. */
/* Shadows and fades are slynx-wm's to draw, so the live theme in here can't show them on real
 * windows. While they're changed and not saved, this window says how they'd be
 * (_SLYNX_PREVIEW_EFFECTS: shadows, fades) and slynx-wm shows that; saved, dropped, or this window
 * gone (even crashed), the note goes and slynx-wm follows the saved theme again. */
static void effects_note(SysForm *f, int on)
{
    SxWindow *w = form_window(f);
    Display *d = w->app->dpy;
    Atom note = XInternAtom(d, "_SLYNX_PREVIEW_EFFECTS", False);
    if (on) {
        long v[2] = { sx_theme_bool("shadows", 0), sx_theme_bool("fades", 0) };
        XChangeProperty(d, w->win, note, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) v, 2);
    } else {
        XDeleteProperty(d, w->win, note);
    }
    XFlush(d);
}

int languages_differ(void);             /* languages.c: the locale's language isn't slynx's */

/* who made the theme and a line about it (theme-author, theme-about): typed here, or not at all.
 * Untouched, a theme saved as new starts without the old one's: no author, the line in words */
static SxWidget *AUTHOR_FIELD, *ABOUT_FIELD;
static int AUTHOR_TOUCHED, ABOUT_TOUCHED;

static void on_set(SysForm *f, const char *var)
{
    SxApp *a = form_window(f)->app;
    if ((!strcmp(var, "scale") || !strcmp(var, "other-scale")) && TAB == TAB_SCREEN)
        form_show_apply(f, 1);          /* the scale changed: Apply / Revert on the Screen tab too */
    if (!strcmp(var, "theme-author") || !strcmp(var, "theme-about")) {
        int about = var[6] == 'a' && var[7] == 'b';
        *(about ? &ABOUT_TOUCHED : &AUTHOR_TOUCHED) = 1;
        SxWidget *field = about ? ABOUT_FIELD : AUTHOR_FIELD;
        const char *kept = sx_theme_get(var);   /* too long, or a #: the field shows what's kept */
        if (field && kept) {
            const char *typed = sx_entry_get(field);
            int chars = 0;
            for (const char *p = typed; *p; p++)
                chars += ((unsigned char) *p & 0xc0) != 0x80;
            if (strchr(typed, '#') || chars > (about ? SX_THEME_ABOUT_MAX : SX_THEME_AUTHOR_MAX))
                sx_entry_set(field, kept);
        }
        return;
    }
    if (!strcmp(var, "locale") || !strcmp(var, "lang")) {   /* the dates' choice: only when they differ */
        form_show_group(f, G_DATES, languages_differ());
        return;
    }
    if (!strcmp(var, "shadows") || !strcmp(var, "fades"))
        effects_note(f, 1);             /* real windows show it too, until saved or dropped */
    else if (!strncmp(var, "theme-", 6) && strcmp(var, "theme-name") && strcmp(var, "theme-mode")) {
        if (!strcmp(var, "theme-harmony"))     /* a harmony again: its own colours 2 and 3 */
            for (int i = 0; i < 2; i++)
                sx_theme_set(a, i ? "theme-color3" : "theme-color2", "");
        if (!strcmp(var, "theme-tone")) {      /* Dark ↔ Light: your own colours can't come along */
            sx_theme_set(a, "theme-own", "");
            sx_theme_set(a, "selection", "$accent");
        }
        if (!strcmp(var, "theme-tint") && !is_auto()) {   /* the windows tinted: a loaded or hand-made */
            own_add(a, "desktop");                       /* theme keeps its desktop's colours */
            own_add(a, "desktop-to");
        }
        sx_theme_set(a, "theme-mode", "auto");
        work_out(f, 1);
    } else if (!strcmp(var, "icon-color") || !strcmp(var, "icon-color-to")) {
        sx_theme_set(a, "icon-colors", "own");   /* set by hand: the icons' own now (↺: the theme's again) */
    } else if (!strcmp(var, "desktop-mode") || !strcmp(var, "desktop-direction")) {
        show_mode(f);
    } else if (!strncmp(var, "icon-", 5)) {
        ;                               /* the icons' other settings: not colours of the windows */
    } else if (strcmp(var, "theme-name")) {    /* a colour by hand */
        if (!strcmp(var, "surface"))
            sx_theme_set(a, "border", sx_theme_get("surface"));
        else if (!strcmp(var, "dim"))
            sx_theme_set(a, "disabled", sx_theme_get("dim"));
        int role = 0;
        for (size_t i = 0; i < sizeof OWN_ROLES / sizeof OWN_ROLES[0]; i++)
            role |= !strcmp(var, OWN_ROLES[i]);
        if (role)                       /* yours now: playing with the accents leaves it be */
            own_add(a, var);
        else if (strstr(var, "colo"))
            sx_theme_set(a, "theme-mode", "custom");
    }
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

/* a theme's name in words ("Midnight Lemon"): a mood from its tone, a colour from
 * the hue of its base colour (a custom theme's accent). Our own word lists, nothing downloaded.
 * roll 0: the same name for the same theme; else another pairing (the dice) */
static const struct { double upto; const char *word[2]; } HUES[] = {
    { 15, { "Cherry", "Ruby" } },    { 40, { "Coral", "Peach" } },     { 55, { "Amber", "Honey" } },
    { 70, { "Lemon", "Citrus" } },   { 100, { "Lime", "Fern" } },      { 150, { "Mint", "Jade" } },
    { 185, { "Teal", "Lagoon" } },   { 215, { "Sky", "Azure" } },      { 245, { "Cobalt", "Sapphire" } },
    { 280, { "Violet", "Iris" } },   { 320, { "Plum", "Orchid" } },    { 345, { "Rose", "Blossom" } },
    { 361, { "Cherry", "Ruby" } },
};
static SxWidget *NAME_FIELD;            /* the Name field (with the others further down) */
static const char *const DARK_MOODS[] = { "Midnight", "Dusk", "Velvet", "Neon" };
static const char *const LIGHT_MOODS[] = { "Dawn", "Frost" };

static int name_words(char *out, size_t n, int roll)
{
    const char *hex = is_auto() ? sx_theme_get("theme-base") : sx_theme_get("accent");
    const char *tone = sx_theme_get("theme-tone"), *harmony = sx_theme_get("theme-harmony");
    double hue;
    if (!hex || !sx_color_hue(hex, &hue))
        return 0;
    int light = tone && !strcmp(tone, "light");
    const char *const *moods = light ? LIGHT_MOODS : DARK_MOODS;
    int nm = light ? 2 : 4, k = 0;
    while (HUES[k].upto < hue && HUES[k + 1].upto <= 361)
        k++;
    int mood = (int) (harmony ? strlen(harmony) : 0) % nm, syn = 0;
    if (roll) {                         /* the dice: another mood, maybe the colour's other word */
        mood = (mood + 1 + rand() % nm) % nm;
        syn = rand() % 2;
    }
    snprintf(out, n, "%s %s", moods[mood], HUES[k].word[syn]);
    return 1;
}

/* a line about the theme, from its own data: "Light, monochrome cobalt, a soft 3D touch".
 * roll: another wording (the dice) */
static int about_words(char *out, size_t n, int roll)
{
    const char *hex = is_auto() ? sx_theme_get("theme-base") : sx_theme_get("accent");
    const char *tone = sx_theme_get("theme-tone"), *harmony = sx_theme_get("theme-harmony");
    double hue;
    if (!hex || !sx_color_hue(hex, &hue))
        return 0;
    int k = 0;
    while (HUES[k].upto < hue && HUES[k + 1].upto <= 361)
        k++;
    char colour[32];
    snprintf(colour, sizeof colour, "%s", HUES[k].word[roll ? rand() % 2 : 0]);
    colour[0] = (char) tolower((unsigned char) colour[0]);
    static const char *const HARM[][2] = {
        { "monochromatic", "monochrome" }, { "analogous", "analogous" }, { "complementary", "complementary" },
        { "split", "split" }, { "triadic", "triadic" }, { "tetradic", "tetradic" },
    };
    const char *harm = "";
    for (size_t i = 0; is_auto() && harmony && i < sizeof HARM / sizeof HARM[0]; i++)
        if (!strcmp(harmony, HARM[i][0]))
            harm = HARM[i][1];
    const char *light = tone && !strcmp(tone, "light") ? "Light" : "Dark";
    /* what else it has: the 3D look, the corners, the desktop */
    const char *more[4];
    int nm = 0;
    const char *bv = sx_theme_get("bevel"), *rad = sx_theme_get("radius"), *dm = sx_theme_get("desktop-mode"),
               *pic = sx_theme_get("desktop-picture");
    int bevel = bv ? atoi(bv) : 0, radius = rad ? atoi(rad) : 0;
    more[nm++] = bevel >= 40 ? "a bold 3D look" : bevel > 0 ? "a soft 3D touch" : "flat buttons";
    if (radius == 0)
        more[nm++] = "sharp corners";
    else if (radius >= 8)
        more[nm++] = "round corners";
    if (pic && *pic)
        more[nm++] = "a picture on the desktop";
    else if (dm && !strncmp(dm, "gradient", 8))
        more[nm++] = "a gradient desktop";
    const char *m1 = more[roll ? rand() % nm : 0], *m2 = nm > 1 ? more[roll ? rand() % nm : 1] : NULL;
    if (m2 == m1)
        m2 = NULL;
    char lower[8];
    snprintf(lower, sizeof lower, "%s", light);
    lower[0] = (char) tolower((unsigned char) lower[0]);
    switch (roll ? rand() % 3 : 0) {
    case 1:
        snprintf(out, n, "%s%s%s in %s, %s%s%s", *harm ? harm : "", *harm ? " " : "", colour, lower, m1,
                 m2 ? ", " : "", m2 ? m2 : "");
        out[0] = (char) toupper((unsigned char) out[0]);
        break;
    case 2:
        snprintf(out, n, "A %s %s theme with %s%s%s", lower, colour, m1, m2 ? " and " : "", m2 ? m2 : "");
        break;
    default:
        snprintf(out, n, "%s, %s%s%s, %s%s%s", light, *harm ? harm : "", *harm ? " " : "", colour, m1,
                 m2 ? ", " : "", m2 ? m2 : "");
    }
    sx_theme_words(out, SX_THEME_ABOUT_MAX);
    return 1;
}

static void on_about_dice(SxWidget *w, void *data)
{
    (void) data;
    static int seeded;
    if (!seeded++)
        srand((unsigned) time(NULL) ^ (unsigned) getpid() ^ 0x5a5a);
    char about[128];
    if (ABOUT_FIELD && about_words(about, sizeof about, 1)) {
        sx_entry_set(ABOUT_FIELD, about);
        sx_widget_changed(ABOUT_FIELD);     /* into the theme, as typed */
    }
    (void) w;
}

static void on_dice(SxWidget *w, void *data)
{
    (void) w; (void) data;
    static int seeded;
    if (!seeded++)
        srand((unsigned) time(NULL) ^ (unsigned) getpid());
    char name[64];
    if (NAME_FIELD && name_words(name, sizeof name, 1))
        sx_entry_set(NAME_FIELD, name);
}

/* a name when you gave none: its name in words ("Midnight Lemon"), else the colour, the harmony
 * and the tone ("d4ff02 triadic dark"), or for a custom theme its accent */
static void made_up_name(char *out, size_t n)
{
    if (name_words(out, n, 0))
        return;
    const char *base = sx_theme_get("theme-base"), *acc = sx_theme_get("accent");
    if (is_auto())
        snprintf(out, n, "%s %s %s", base && base[0] == '#' ? base + 1 : "theme", sx_theme_get("theme-harmony"),
                 sx_theme_get("theme-tone"));
    else
        snprintf(out, n, "custom %s", acc && acc[0] == '#' ? acc + 1 : "theme");
}

/* only what makes a good file name: letters, digits, space, - _ . (a / would be a folder) */
static void file_name(char *s)
{
    for (char *p = s; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr(" -_.", *p) && !((unsigned char) *p & 0x80))
            *p = '-';
    while (*s == '.')
        *s++ = '-';                 /* no hidden files, no ".." */
}

/* the Name field: empty, for a new name; beside it the one in use. Saving under a name that is
 * taken asks first (the button says "Replace …?"), a second click replaces it. */
static SxWidget *NAME_FIELD, *NAME_NOW, *SAVE_BUTTON, *SAVE_THIS;
static char ARMED[128];                 /* "Replace …?" was asked for this name */

static void show_name(void)
{
    const char *now = sx_theme_get("theme-name");
    char s[160];
    snprintf(s, sizeof s, now && *now ? _("Editing \"%s\"") : _("A new theme (not saved yet)"), now);
    if (NAME_NOW)
        sx_label_set(NAME_NOW, s);
    if (SAVE_BUTTON)
        sx_button_set_text(SAVE_BUTTON, _("Save"));
    if (SAVE_THIS)
        sx_widget_disable(SAVE_THIS, !(now && *now));
    ARMED[0] = 0;
    AUTHOR_TOUCHED = ABOUT_TOUCHED = 0;
}

static int theme_taken(const char *name)
{
    char dir[1024], path[1300], file[256];
    sx_themes_dir(dir, sizeof dir);
    sx_theme_file_name(name, file, sizeof file);
    snprintf(path, sizeof path, "%s/%s", dir, file);
    return access(path, F_OK) == 0;
}

static void on_name(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (*ARMED) {                       /* a new name: the question is off */
        ARMED[0] = 0;
        sx_button_set_text(SAVE_BUTTON, _("Save"));
    }
}

/* Save: the changes under the theme's own name */
static void on_save_this(SxWidget *w, void *data)
{
    (void) data;
    SxApp *a = w->win->app;
    const char *now = sx_theme_get("theme-name");
    if (!now || !*now)
        return;
    char name[128];
    snprintf(name, sizeof name, "%s", now);
    if (!sx_theme_save(a) || !sx_theme_save_as(name)) {
        sys_status(_("Couldn't save the theme."));
        return;
    }
    if (!sx_settings_save(a, "wm")) {   /* the wallpaper for all: None, Picture or Slideshow, its folder, how often */
        sys_status(_("Couldn't write ~/.config/slynx/wm."));
        return;
    }
    wall_remember();
    form_clean(FORM);
    char msg[200];
    snprintf(msg, sizeof msg, _("\"%s\" saved, and in use."), name);
    sys_status(msg);
    sys_go("desktop/appearance");       /* Themes shows it as saved now, not after a restart */
}

static void on_save(SxWidget *w, void *data)
{
    (void) data;
    SxApp *a = w->win->app;
    char name[128];
    const char *given = NAME_FIELD ? sx_entry_get(NAME_FIELD) : "";
    if (*given)
        snprintf(name, sizeof name, "%s", given);
    else
        made_up_name(name, sizeof name);
    file_name(name);
    if (theme_taken(name) && strcmp(ARMED, name)) {
        snprintf(ARMED, sizeof ARMED, "%s", name);
        char t[200];
        snprintf(t, sizeof t, _("Replace %.60s?"), name);
        sx_button_set_text(SAVE_BUTTON, t);
        sys_status(_("A theme of yours has that name: click again to replace it, or give another name."));
        return;
    }
    sx_theme_set(a, "theme-name", name);        /* the theme knows its own name */
    if (!AUTHOR_TOUCHED)                        /* the old one's author and line don't come along */
        sx_theme_set(a, "theme-author", "");
    if (!ABOUT_TOUCHED) {
        char about[128];
        sx_theme_set(a, "theme-about", about_words(about, sizeof about, 0) ? about : "");
    }
    form_theme_refresh(FORM);
    if (!sx_theme_save(a) || !sx_theme_save_as(name)) {
        sys_status(_("Couldn't save the theme."));
        return;
    }
    if (!sx_settings_save(a, "wm")) {   /* the wallpaper for all: None, Picture or Slideshow, its folder, how often */
        sys_status(_("Couldn't write ~/.config/slynx/wm."));
        return;
    }
    wall_remember();
    form_clean(FORM);
    if (NAME_FIELD)
        sx_entry_set(NAME_FIELD, "");
    show_name();
    char msg[200];
    snprintf(msg, sizeof msg, _("Saved as \"%s\" (the Themes tab), and in use now."), name);
    sys_status(msg);
    sys_go("desktop/appearance");       /* the new one in Themes now, not after a restart */
}

/* ↺ by the name: the whole theme back as it was last saved (colours, windows, corners,
 * icons, all of it), not as slynx ships it: that's Themes → slynx → Use */
static void on_back_to_saved(SxWidget *w, void *data)
{
    (void) w; (void) data;
    form_theme_load(FORM);
    show_mode(FORM);
    work_out(FORM, 0);
    show_name();
    form_clean(FORM);
    sys_status(_("Back to how it was last saved."));
}

/* the one Save: a name typed, or a theme with no name yet: a new one; else this one */
static void on_save_any(SxWidget *w, void *data)
{
    const char *now = sx_theme_get("theme-name"), *given = NAME_FIELD ? sx_entry_get(NAME_FIELD) : "";
    if (*given || !now || !*now)
        on_save(w, data);
    else
        on_save_this(w, data);
}

/* the GTK themes on this machine: folders with a gtk-3.0 inside (system and your own) */
#define MAX_GTK 64
static char GTK_NAMES[MAX_GTK][256];
static const char *GTK_VALUES[MAX_GTK + 1], *GTK_LABELS[MAX_GTK + 1];

/* ---- Icons: slynx only (a letter where it has none), slynx with a backup (the GTK theme's
 * icons, libslynx's sx_gtk_icon_theme, fill in what it lacks), or custom: any icon theme on this
 * computer, and one of your own added from an archive (a path, or dropped on the window). The
 * theme variables behind it: icons-ours-only, icon-theme, icon-backup. ---- */
#define MAX_ICONS 64
static char ICON_NAMES[MAX_ICONS][256];
static const char *ICON_LIST[MAX_ICONS];
static int N_ICONS;

/* every icon theme here (a folder with an index.theme that has a Directories line: cursor themes
 * have an index.theme too, but no icons); not slynx's own, that's the first choice */
static void icon_themes(void)
{
    N_ICONS = 0;
    const char *home = getenv("HOME");
    char dirs[4][1024];
    snprintf(dirs[0], sizeof dirs[0], "%s/.local/share/icons", home ? home : "");
    snprintf(dirs[1], sizeof dirs[1], "%s/.icons", home ? home : "");
    snprintf(dirs[2], sizeof dirs[2], "/usr/local/share/icons");
    snprintf(dirs[3], sizeof dirs[3], "/usr/share/icons");
    for (int k = 0; k < 4; k++) {
        DIR *d = opendir(dirs[k]);
        struct dirent *e;
        while (d && (e = readdir(d)) && N_ICONS < MAX_ICONS) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "default") || !strcmp(e->d_name, "slynx") ||
                !strcmp(e->d_name, "hicolor") || !strcmp(e->d_name, "slynx-colors"))     /* the copy for GTK */
                continue;
            char p[1400], line[512];
            if (!sx_fits(p, "%s/%s/index.theme", dirs[k], e->d_name))    /* a cut path is another one */
                continue;
            FILE *f = fopen(p, "r");
            int icons = 0;
            while (f && !icons && fgets(line, sizeof line, f))
                icons = !strncmp(line, "Directories=", 12);
            if (f)
                fclose(f);
            int seen = 0;
            for (int i = 0; i < N_ICONS; i++)
                seen |= !strcmp(ICON_NAMES[i], e->d_name);
            if (!icons || seen)
                continue;
            snprintf(ICON_NAMES[N_ICONS], sizeof ICON_NAMES[0], "%s", e->d_name);
            ICON_LIST[N_ICONS] = ICON_NAMES[N_ICONS];
            N_ICONS++;
        }
        if (d)
            closedir(d);
    }
}

static int icon_mode(void)
{
    const char *t = sx_theme_get("icon-theme");
    if (sx_theme_bool("icons-ours-only", 0))
        return 0;
    return t && *t && strcmp(t, "auto") && strcmp(t, "slynx") && strcmp(t, "gtk") ? 2 : 1;
}

static void show_icons(SysForm *f)
{
    if (!ICON_RADIO[0])
        return;
    int mode = icon_mode();
    for (int i = 0; i < 3; i++)
        sx_check_set(ICON_RADIO[i], i == mode);
    const char *t = sx_theme_get("icon-theme");
    for (int i = 0; i < N_ICONS; i++)
        if (t && !strcmp(t, ICON_NAMES[i]))
            sx_dropdown_set(ICON_PICK, i);
    form_show_group(f, G_CUSTOM, mode == 2);
}

static void icons_to_theme(SxApp *a, int mode)
{
    sx_theme_put("icons-ours-only", mode == 0 ? "on" : "off");
    sx_theme_put("icon-theme", mode == 2 && N_ICONS ? ICON_NAMES[sx_dropdown_get(ICON_PICK)] : "auto");
    sx_theme_put("icon-backup", mode == 1 ? "gtk" : "");
    sx_theme_apply_now(a);
    form_show_group(FORM, G_CUSTOM, mode == 2);
    form_changed(FORM);
    if (PREVIEW)
        sx_widget_redraw(PREVIEW);
}

static void on_icon_radio(SxWidget *w, void *data)
{
    if (sx_check_get(w))
        icons_to_theme(w->win->app, (int) (intptr_t) data);
}

static void on_icon_pick(SxWidget *w, void *data)
{
    (void) data;
    icons_to_theme(w->win->app, 2);
}

/* ---- your own icon theme from an archive: unpacked into ~/.local/share/icons ---- */
static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
    (void) st; (void) flag; (void) ftw;
    return remove(p);
}

/* argv run and waited for, output to the session log; 1 when it went fine */
static int run_wait(char *const argv[])
{
    return sx_run(argv, NULL, NULL, 0, NULL) == 0;
}

/* the icon themes in dir and one level down: moved into icons/; the first one's name into name */
static int take_themes(const char *dir, const char *icons, char *name, size_t n, int depth)
{
    int got = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        /* a theme's name goes into slynx's and Qt's settings files: letters, digits, ._ +- only
         * (security review: a folder name with a line break added lines of its own) */
        if (e->d_name[0] == '.' ||
            strspn(e->d_name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._ +-") != strlen(e->d_name))
            continue;
        char p[2048], idx[2100], line[512];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        snprintf(idx, sizeof idx, "%s/index.theme", p);
        FILE *f = fopen(idx, "r");
        int icons_here = 0;
        while (f && !icons_here && fgets(line, sizeof line, f))
            icons_here = !strncmp(line, "Directories=", 12);
        if (f)
            fclose(f);
        if (icons_here) {
            char to[2048];
            snprintf(to, sizeof to, "%s/%s", icons, e->d_name);
            if (access(to, F_OK) == 0 || rename(p, to) != 0)
                continue;               /* one of that name is there: it stays as it is */
            if (!got++)
                snprintf(name, n, "%s", e->d_name);
        } else if (depth < 1) {
            struct stat st;
            if (stat(p, &st) == 0 && S_ISDIR(st.st_mode))
                got += take_themes(p, icons, got ? (char[256]) { 0 } : name, got ? 256 : n, depth + 1);
        }
    }
    if (d)
        closedir(d);
    return got;
}

static void add_icon_theme(SxApp *a, const char *archive)
{
    if (!archive || !*archive)
        return;
    if (access(archive, R_OK) != 0) {
        sys_status(_("That file isn't there."));
        return;
    }
    const char *home = getenv("HOME");
    char icons[1024], tmp[1100];
    snprintf(icons, sizeof icons, "%s/.local/share/icons", home ? home : "");
    sx_mkdirs(icons, 0755);
    snprintf(tmp, sizeof tmp, "%s/.slynx-adding-XXXXXX", icons);
    if (!mkdtemp(tmp)) {
        sys_status(_("Couldn't make a folder in ~/.local/share/icons."));
        return;
    }
    size_t l = strlen(archive);
    int zip = l > 4 && !strcasecmp(archive + l - 4, ".zip");
    /* GNU tar and unzip both refuse names that climb out (/, ..): what's packed stays in tmp */
    char *tar[] = { "tar", "-xf", (char *) archive, "-C", tmp, "--no-same-owner", NULL },
         *unz[] = { "unzip", "-q", "-o", (char *) archive, "-d", tmp, NULL };
    int ok = run_wait(zip ? unz : tar);
    char name[256] = "";
    int got = ok ? take_themes(tmp, icons, name, sizeof name, 0) : 0;
    nftw(tmp, rm_one, 16, FTW_DEPTH | FTW_PHYS);
    if (!ok) {
        sys_status(zip ? _("Couldn't unpack it (is unzip installed?).") : _("Couldn't unpack it."));
        return;
    }
    if (!got) {
        sys_status(_("No icon theme in it (or one of that name is there already)."));
        return;
    }
    icon_themes();
    int sel = 0;
    for (int i = 0; i < N_ICONS; i++)
        if (!strcmp(ICON_NAMES[i], name))
            sel = i;
    sx_dropdown_set_items(ICON_PICK, ICON_LIST, N_ICONS, sel);
    sx_check_set(ICON_RADIO[2], 1);
    icons_to_theme(a, 2);
    if (ICON_PATH)
        sx_entry_set(ICON_PATH, "");
    char msg[400];
    snprintf(msg, sizeof msg, _("\"%s\" added and in use: Save keeps it in the theme."), name);
    sys_status(msg);
}

static void on_icon_add(SxWidget *w, void *data)
{
    (void) data;
    add_icon_theme(w->win->app, sx_entry_get(ICON_PATH));
}

/* an archive dropped on the window, while Edit is shown */
static void on_drop(SxWindow *w, char **paths, int n, void *data)
{
    (void) data;
    if (n < 1 || !sys_form_is(FORM, FORM_TOKEN) || TAB != TAB_THEME || !ICON_PICK)
        return;
    add_icon_theme(w->app, paths[0]);
}

static int gtk_themes(void)
{
    int n = 0;
    GTK_VALUES[n] = "", GTK_LABELS[n] = N_("Adwaita (light or dark, as the theme is)");
    n++;
    const char *home = getenv("HOME");
    char dirs[3][1024];
    snprintf(dirs[0], sizeof dirs[0], "/usr/share/themes");
    snprintf(dirs[1], sizeof dirs[1], "%s/.themes", home ? home : "");
    snprintf(dirs[2], sizeof dirs[2], "%s/.local/share/themes", home ? home : "");
    for (int k = 0; k < 3; k++) {
        DIR *d = opendir(dirs[k]);
        struct dirent *e;
        while (d && (e = readdir(d)) && n < MAX_GTK) {
            if (e->d_name[0] == '.')
                continue;
            char p[1400];
            if (!sx_fits(p, "%s/%s/gtk-3.0", dirs[k], e->d_name))
                continue;
            DIR *g = opendir(p);
            if (!g)
                continue;
            closedir(g);
            int seen = 0;
            for (int i = 1; i < n; i++)
                seen |= !strcmp(GTK_NAMES[i], e->d_name);
            if (seen)
                continue;
            snprintf(GTK_NAMES[n], sizeof GTK_NAMES[0], "%s", e->d_name);
            GTK_VALUES[n] = GTK_LABELS[n] = GTK_NAMES[n];
            n++;
        }
        if (d)
            closedir(d);
    }
    return n;
}

/* ---- Saved themes: yours, then the ones that come with slynx ---- */
#define MAX_SAVED 64
static struct {
    char name[MAX_SAVED][256];
    char path[MAX_SAVED][1400];
    int system[MAX_SAVED];
    int n, armed;                   /* armed: Delete clicked once, waiting for the second (-1 none) */
    SxWidget *del[MAX_SAVED];
} SAVED;

static int by_name(const void *a, const void *b)
{
    return strcasecmp(a, b);
}

static int theme_line_ok(const char *line);

/* a real theme: a small text file whose lines are "name = value", a colour among them
 * (a README, a picture, anything else beside the themes isn't one) */
static int is_theme(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 65536)
        return 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[1024];
    int colour = 0, ok = 1;
    while (ok && fgets(line, sizeof line, f)) {
        if (!theme_line_ok(line))
            ok = 0;                     /* not a theme's line (a README, a picture) */
        char key[64];
        if (sscanf(line, " %63[a-z0-9-] =", key) == 1 &&
            (!strcmp(key, "background") || !strcmp(key, "accent") || !strcmp(key, "theme-base")))
            colour = 1;
    }
    fclose(f);
    return ok && colour;
}

/* its name: theme-name in it, else the file's (_ as spaces, without .slynxtheme) */
static void theme_shown_name(const char *path, const char *file, char *out, size_t n)
{
    SxThemeFile *tf = sx_theme_file_load(path);
    const char *tn = tf ? sx_theme_file_get(tf, "theme-name") : NULL;
    if (tn && *tn) {
        snprintf(out, n, "%.255s", tn);
    } else {
        snprintf(out, n, "%.255s", file);
        char *ext = strstr(out, SX_THEME_EXT);
        if (ext && !ext[strlen(SX_THEME_EXT)])
            *ext = 0;
        for (char *p = out; *p; p++)
            if (*p == '_')
                *p = ' ';
    }
    if (tf)
        sx_theme_file_free(tf);
}

static void read_dir(const char *dir, int system)
{
    char names[MAX_SAVED][256];
    int n = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_SAVED)
        if (e->d_name[0] != '.' && !strstr(e->d_name, ".new"))
            snprintf(names[n++], sizeof names[0], "%s", e->d_name);
    if (d)
        closedir(d);
    qsort(names, (size_t) n, sizeof names[0], by_name);
    for (int i = 0; i < n && SAVED.n < MAX_SAVED; i++) {
        char path[1400], shown[256];
        if (!sx_fits(path, "%s/%s", dir, names[i]) || !is_theme(path))
            continue;
        theme_shown_name(path, names[i], shown, sizeof shown);
        int seen = 0;               /* one of yours with the same name wins */
        for (int k = 0; k < SAVED.n; k++)
            seen |= !strcmp(SAVED.name[k], shown);
        if (seen)
            continue;
        if (!sx_fits(SAVED.name[SAVED.n], "%s", shown) || !sx_fits(SAVED.path[SAVED.n], "%s", path))
            continue;
        SAVED.system[SAVED.n++] = system;
    }
}

static void on_use(SxWidget *w, void *data)
{
    int i = (int) (long) data;
    char msg[400];
    if (sx_theme_use_file(w->win->app, SAVED.path[i]))
        snprintf(msg, sizeof msg, _("\"%s\" is the theme now."), SAVED.name[i]);
    else
        snprintf(msg, sizeof msg, _("Couldn't use \"%s\"."), SAVED.name[i]);
    sys_status(msg);
    sys_go("desktop/appearance");   /* again: the Theme tab shows it, "in use" moves */
}

static int own_picture(const char *theme, char *name, size_t nn, char *path, size_t pn);
static int picture_shared(const char *name, const char *except);

static void on_delete(SxWidget *w, void *data)
{
    int i = (int) (long) data;
    char msg[400];
    if (SAVED.armed != i) {         /* the first click: ask */
        if (SAVED.armed >= 0)
            sx_button_set_text(SAVED.del[SAVED.armed], _("Delete"));
        SAVED.armed = i;
        sx_button_set_text(w, _("Really delete?"));
        snprintf(msg, sizeof msg, _("Click again to delete \"%s\"."), SAVED.name[i]);
        sys_status(msg);
        return;
    }
    char pname[256], ppath[1400];
    int pic = !SAVED.system[i] && own_picture(SAVED.path[i], pname, sizeof pname, ppath, sizeof ppath);
    if (unlink(SAVED.path[i]) == 0) {
        if (pic && !picture_shared(pname, SAVED.path[i]))
            unlink(ppath);              /* the picture it brought, used by no other theme */
        snprintf(msg, sizeof msg, _("\"%s\" is deleted."), SAVED.name[i]);
    } else
        snprintf(msg, sizeof msg, _("Couldn't delete \"%s\"."), SAVED.name[i]);
    sys_status(msg);
    sys_go("desktop/appearance");
}

/* timezone.c: the time zone, on the Language tab */
void timezone_build(SysForm *f);
int timezone_changed(void);
int timezone_apply(char *msg, int len);
void timezone_revert(void);
int timezone_busy(void);
int screen_changed(void);              /* screen.c: the screens were changed, not applied yet */
/* languages.c: more languages, into your own folder */
const char *language_name(const char *code);
void languages_more(SxWidget *w, void *data);
void languages_import(SxWidget *w, void *data);
int locales_installed(char ***out);
void locale_label_of(const char *code, char *out, size_t n);
/* workspaces.c: the Workspaces tab (how many, the tiling templates) */
void workspaces_build(SysForm *f);
int workspaces_changed(void);
int workspaces_apply(SxApp *app, char *msg, int len);
void workspaces_revert(void);
void workspaces_shown(void);

/* the language as saved, to see whether the Language tab was left with a choice not applied */
static char LANG_SAVED[3][160];
static int LANG_WAS_DIRTY;              /* the page had changes not applied before the Language tab */
static const char *const LANG_KEYS[3] = { "lang", "locale", "dates" };

static void lang_remember(void)
{
    for (int i = 0; i < 3; i++) {
        const char *v = sx_setting_get("language", LANG_KEYS[i]);
        snprintf(LANG_SAVED[i], sizeof LANG_SAVED[i], "%s", v ? v : "");
    }
}

static int lang_changed(void)
{
    for (int i = 0; i < 3; i++) {
        const char *v = sx_setting_get("language", LANG_KEYS[i]);
        if (strcmp(LANG_SAVED[i], v ? v : ""))
            return 1;
    }
    return 0;
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    int from = TAB;
    TAB = sx_tabs_get(w) + 1;
    sys_status("");                     /* the last tab's message doesn't stay */
    if (from == TAB_THEME && TAB != TAB_THEME && form_dirty(FORM)) {
        /* left without saving: the theme as it was */
        form_theme_load(FORM);
        show_mode(FORM);
        work_out(FORM, 0);
        form_clean(FORM);
        effects_note(FORM, 0);
        sys_status(_("Not saved: the theme is as it was."));
    }
    if (from == TAB_LANGUAGE && TAB != TAB_LANGUAGE && lang_changed()) {
        /* left without Apply: the choice goes, as with the theme */
        sx_settings_forget("language");
        form_theme_refresh(FORM);
        if (!LANG_WAS_DIRTY)
            form_clean(FORM);
        sys_status(_("Language choice was not saved."));
    }
    if (TAB == TAB_LANGUAGE && from != TAB_LANGUAGE)
        LANG_WAS_DIRTY = form_dirty(FORM);
    form_show_tab(FORM, TAB);
    if (TAB == TAB_WORKSPACES)
        workspaces_shown();             /* only the zones its shape has */
    form_show_apply(FORM, TAB == TAB_FONTS || TAB == TAB_TOUCH || TAB == TAB_LANGUAGE || (TAB == TAB_SCREEN && (screen_changed() || form_dirty(FORM))) ||
                         (TAB == TAB_WORKSPACES && workspaces_changed()));   /* Screen: when the screens or the scale changed */
}

/* ---- Import… and Export…: a theme is one small text file; its wallpaper travels beside it ----
 * Import: a theme file you picked goes into ~/.config/slynx/themes (another name if one is there
 * already: "lynx 2"); if it names a picture (desktop-picture: its file name counts, the path
 * doesn't) and that picture lies next to the theme file, the theme points at it there (nothing is
 * copied anywhere). From the internet, so checked: only "key = value" lines and comments,
 * at most 64 KB; the picture a real one (PNG, JPEG, WebP, SVG), at most 32 MB.
 * Export: the theme file and its picture (the file name only in the copy) into a folder you pick. */
#define THEME_MAX (64 * 1024)
#define PICTURE_MAX (32L * 1024 * 1024)

static int copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wbx") : NULL;
    char buf[65536];
    size_t n;
    int ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, n, out) == n;
    if (in)
        fclose(in);
    if (out && fclose(out) != 0)
        ok = 0;
    if (!ok && out)
        unlink(to);
    return ok;
}

/* a name for a file: letters, digits, space . _ - ; not starting with a dot */
static int clean_name(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (const char *s = in; *s && k + 1 < n; s++)
        if (isalnum((unsigned char) *s) || strchr(" ._-", *s) || (unsigned char) *s >= 0x80)
            out[k++] = *s;
    out[k] = 0;
    while (out[0] == '.' || out[0] == ' ')
        memmove(out, out + 1, strlen(out));
    return *out != 0;
}

/* dir/name, or dir/name 2 … when taken; 0: none free */
static int free_path(const char *dir, const char *name, const char *ext, char *out, size_t n)
{
    struct stat st;
    for (int i = 1; i < 100; i++) {
        if (i == 1)
            snprintf(out, n, "%s/%s%s", dir, name, ext);
        else
            snprintf(out, n, "%s/%s_%d%s", dir, name, i, ext);
        if (lstat(out, &st) != 0)
            return 1;
    }
    return 0;
}

/* a picture's extension, lower case (".jpg"); "" without one */
static void pic_ext(const char *name, char *out, size_t n)
{
    const char *dot = strrchr(name, '.'), *slash = strrchr(name, '/');
    out[0] = 0;
    if (!dot || (slash && dot < slash) || strlen(dot) > 6)
        return;
    snprintf(out, n, "%s", dot);
    for (char *p = out; *p; p++)
        *p = (char) tolower((unsigned char) *p);
}

/* the picture a theme file names, when it lies in your wallpapers folder (one Import brought) */
static int own_picture(const char *theme, char *name, size_t nn, char *path, size_t pn)
{
    SxThemeFile *tf = sx_theme_file_load(theme);
    const char *v = tf ? sx_theme_file_get(tf, "desktop-picture") : NULL;
    int ok = v && *v && !strchr(v, '/') && (size_t) snprintf(name, nn, "%s", v) < nn;
    if (tf)
        sx_theme_file_free(tf);
    if (!ok)
        return 0;
    char dir[1024];
    sx_user_wallpapers_dir(dir, sizeof dir);
    return (size_t) snprintf(path, pn, "%s/%s", dir, name) < pn && access(path, F_OK) == 0;
}

/* another of your themes, or the one in use, names that picture too */
static int picture_shared(const char *name, const char *except)
{
    char dir[1024], cur[1024];
    sx_config_path("slynx/theme", cur, sizeof cur);
    const char *v;
    SxThemeFile *tf = sx_theme_file_load(cur);
    int used = tf && (v = sx_theme_file_get(tf, "desktop-picture")) && !strcmp(v, name);
    if (tf)
        sx_theme_file_free(tf);
    sx_themes_dir(dir, sizeof dir);
    DIR *d = opendir(dir);
    struct dirent *e;
    while (!used && d && (e = readdir(d))) {
        char p[1400];
        if (e->d_name[0] == '.' || !sx_fits(p, "%s/%s", dir, e->d_name) || !strcmp(p, except))
            continue;
        tf = sx_theme_file_load(p);
        used = tf && (v = sx_theme_file_get(tf, "desktop-picture")) && !strcmp(v, name);
        if (tf)
            sx_theme_file_free(tf);
    }
    if (d)
        closedir(d);
    return used;
}

static int theme_line_ok(const char *line)
{
    const char *s = line + strspn(line, " \t");
    if (!*s || *s == '\n' || *s == '#')
        return 1;
    size_t k = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-");
    if (!k)
        return 0;
    s += k;
    s += strspn(s, " \t");
    return *s == '=';
}

static void import_theme(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > THEME_MAX) {
        sys_status(_("Not imported: that isn't a theme file (too big, or not a file)."));
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char *text = calloc(1, (size_t) st.st_size + 1), line[2048], pic[512] = "", given[200] = "";
    size_t k = 0;
    int ok = 1, lines = 0;
    while (ok && fgets(line, sizeof line, f)) {
        ok = theme_line_ok(line);
        char key[64], val[1024];
        if (sscanf(line, " %63[a-z0-9-] = %1023[^\n]", key, val) == 2 && !strcmp(key, "desktop-picture")) {
            const char *base = strrchr(val, '/') ? strrchr(val, '/') + 1 : val;
            if (!sx_fits(pic, "%s", base))
                *pic = 0;
            continue;                   /* written anew below */
        }
        if (sscanf(line, " %63[a-z0-9-] =", key) == 1 && !strcmp(key, "theme-name")) {
            if (sscanf(line, " %63[a-z0-9-] = %199[^\n]", key, val) == 2)
                clean_name(sx_trim(val), given, sizeof given);   /* its own name, with its spaces */
            continue;                   /* written anew below */
        }
        size_t l = strlen(line);
        if (k + l <= (size_t) st.st_size) {
            memcpy(text + k, line, l);
            k += l;
        }
        lines++;
    }
    fclose(f);
    if (!ok || !lines) {
        free(text);
        sys_status(_("Not imported: that isn't a slynx theme (only \"name = value\" lines belong in one)."));
        return;
    }
    /* its name: its own (theme-name), else the file's (_ as spaces, .slynxtheme off), cleaned;
     * its file here: that name with _ for the spaces */
    const char *fbase = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    char name[200], file[200], dir[1024], dest[1400], final_name[200];
    if (*given) {
        snprintf(name, sizeof name, "%s", given);
    } else {
        char bare[200];
        snprintf(bare, sizeof bare, "%s", fbase);
        char *ext = strstr(bare, SX_THEME_EXT);
        if (ext && !ext[strlen(SX_THEME_EXT)])
            *ext = 0;
        for (char *p = bare; *p; p++)
            if (*p == '_')
                *p = ' ';
        if (!clean_name(bare, name, sizeof name))
            snprintf(name, sizeof name, "imported");
    }
    sx_theme_file_name(name, file, sizeof file);
    sx_themes_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    if (!free_path(dir, file, "", dest, sizeof dest)) {
        free(text);
        return;
    }
    snprintf(final_name, sizeof final_name, "%s", strrchr(dest, '/') + 1);   /* "_2" when taken */
    if (strcmp(final_name, file)) {
        for (char *p = final_name; *p; p++)
            if (*p == '_')
                *p = ' ';
    } else {
        snprintf(final_name, sizeof final_name, "%s", name);
    }
    /* its picture: next to the theme file, a real picture, not too big */
    char wp[1400] = "", from[1400], cleaned[400];
    int pic_missing = 0;
    if (*pic && clean_name(pic, cleaned, sizeof cleaned)) {
        if (fbase > path)               /* the theme file's folder, and the picture's name in it */
            snprintf(from, sizeof from, "%.*s/%s", (int) (fbase - path - 1), path, pic);
        else
            snprintf(from, sizeof from, "%s", pic);
        struct stat ps;                 /* into your wallpapers folder, named after the theme */
        if (stat(from, &ps) == 0 && S_ISREG(ps.st_mode) && ps.st_size <= PICTURE_MAX && sx_pic_is_picture(from)) {
            char udir[1024], ext[16], to[1400];
            sx_user_wallpapers_dir(udir, sizeof udir);
            sx_mkdirs(udir, 0755);
            pic_ext(pic, ext, sizeof ext);
            const char *tfile = strrchr(dest, '/') + 1;     /* Morning_Frost → Morning_Frost.jpg */
            if (free_path(udir, tfile, ext, to, sizeof to) && copy_file(from, to))
                snprintf(wp, sizeof wp, "%s", strrchr(to, '/') + 1);
        } else {                        /* not beside it: one of slynx's own (slynx.svg) still counts */
            char there[1400];
            sx_wallpaper_path(pic, there, sizeof there);
            if (!strchr(pic, '/') && access(there, F_OK) == 0)
                snprintf(wp, sizeof wp, "%s", pic);
        }
        pic_missing = !*wp;
    }
    FILE *out = fopen(dest, "wx");
    int written = out != NULL;
    if (out) {
        fprintf(out, "theme-name = %s\n", final_name);
        if (*wp)
            fprintf(out, "desktop-picture = %s\n", wp);
        written = fwrite(text, 1, k, out) == k;
        written &= fclose(out) == 0;
        written = written && sx_theme_write_clean(dest, dest);   /* data and a name: its comments stay outside */
    }
    free(text);
    char msg[600];
    if (!written)
        snprintf(msg, sizeof msg, _("Couldn't write %s."), dest);
    else if (pic_missing)
        snprintf(msg, sizeof msg, _("Imported \"%s\", without its picture (%s wasn't next to it, or isn't a picture)."),
                 final_name, pic);
    else
        snprintf(msg, sizeof msg, *wp ? _("Imported \"%s\", with its picture.") : _("Imported \"%s\"."), final_name);
    sys_status(msg);
    sys_go("desktop/appearance");
}

static int PICKING;

static void import_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    PICKING = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (*path && sys_form_is(FORM, FORM_TOKEN))
        import_theme(path);
}

static void on_import(SxWidget *w, void *data)
{
    (void) data;
    if (PICKING)
        return;
    char start[1024];
    const char *home = getenv("HOME");
    struct stat st;
    snprintf(start, sizeof start, "%s/Downloads", home ? home : "");
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, import_chosen, NULL) >= 0)
        PICKING = 1;
}

static int EXPORTING = -1;              /* the saved theme being exported */

static void export_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    PICKING = 0;
    int i = EXPORTING;
    EXPORTING = -1;
    char dir[1024] = "";
    if (code == 0 && out)
        snprintf(dir, sizeof dir, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*dir || i < 0 || !sys_form_is(FORM, FORM_TOKEN))
        return;
    FILE *in = fopen(SAVED.path[i], "r");
    char dest[1400], line[2048];
    char file[256];
    sx_theme_file_name(SAVED.name[i], file, sizeof file);
    if (!in || !free_path(dir, file, SX_THEME_EXT, dest, sizeof dest)) {
        if (in)
            fclose(in);
        sys_status(_("Couldn't read the theme."));
        return;
    }
    /* its picture: one of slynx's own is named only (everybody has it); any other goes beside the
     * theme with the theme's name (Cobalt_Dawn.jpg), and the theme names that */
    char picfile[1100] = "", newname[300] = "";
    {
        SxThemeFile *tf = sx_theme_file_load(SAVED.path[i]);
        const char *v = tf ? sx_theme_file_get(tf, "desktop-picture") : NULL;
        if (v && *v) {
            char sysdir[1024], ext[16];
            sx_wallpaper_path(v, picfile, sizeof picfile);
            sx_wallpapers_dir(sysdir, sizeof sysdir);
            size_t l = strlen(sysdir);
            if (!strncmp(picfile, sysdir, l) && picfile[l] == '/') {
                snprintf(newname, sizeof newname, "%s", picfile + l + 1);
                picfile[0] = 0;         /* slynx's: nothing to copy */
            } else {
                pic_ext(picfile, ext, sizeof ext);
                snprintf(newname, sizeof newname, "%.*s%s", (int) (strlen(strrchr(dest, '/') + 1) - strlen(SX_THEME_EXT)),
                         strrchr(dest, '/') + 1, ext);
            }
        }
        if (tf)
            sx_theme_file_free(tf);
    }
    FILE *o = fopen(dest, "wx");
    int ok = o != NULL;
    while (ok && fgets(line, sizeof line, in)) {
        char key[64];
        if (sscanf(line, " %63[a-z0-9-] =", key) == 1 && !strcmp(key, "desktop-picture")) {
            if (*newname)
                fprintf(o, "desktop-picture = %s\n", newname);
            continue;
        }
        ok = fputs(line, o) >= 0;
    }
    fclose(in);
    if (o && fclose(o) != 0)
        ok = 0;
    ok = ok && sx_theme_write_clean(dest, dest);    /* data and a name: no comments, no fonts */
    int pic_ok = 1;
    if (ok && *picfile) {
        char to[1400];
        struct stat st;                     /* a path that doesn't fit: the picture isn't copied (said) */
        pic_ok = sx_fits(to, "%s/%s", dir, newname) && (lstat(to, &st) == 0 || copy_file(picfile, to));
    }
    char msg[1600];
    if (!ok)
        snprintf(msg, sizeof msg, _("Couldn't write %s."), dest);
    else if (!pic_ok)
        snprintf(msg, sizeof msg, _("Exported to %s, but its picture couldn't be copied."), dest);
    else
        snprintf(msg, sizeof msg, *picfile ? _("Exported to %s, its picture beside it.") : _("Exported to %s."), dest);
    sys_status(msg);
}

static void on_export(SxWidget *w, void *data)
{
    if (PICKING)
        return;
    EXPORTING = (int) (long) data;
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "folder", (char *) (home ? home : "/"), NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, export_chosen, NULL) >= 0)
        PICKING = 1;
}

/* Edit: that theme in use, and the Edit tab */
static void on_edit(SxWidget *w, void *data)
{
    TAB = TAB_THEME;
    on_use(w, data);
}

/* at logout slynx's colours go from GTK's, Qt's and fontconfig's files and what was there comes back
 * (../bridges/theirs.c), unless this is on; saved at once. Off, on another desktop: they go now */
static void on_everywhere(SxWidget *w, void *data)
{
    (void) data;
    int on = sx_check_get(w);
    sx_setting_put("session", "everywhere", on ? "on" : "off");
    int ok = sx_settings_save(w->win->app, "session");
    if (ok && !on && !sx_in_slynx())
        bridge_leave();
    sys_status(ok ? _("Saved") : _("Couldn't write ~/.config/slynx/session."));
}

static void build_saved(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&SAVED, 0, sizeof SAVED);
    SAVED.armed = -1;
    /* no New theme button: Edit any of them and "or save as new" makes the new one */
    char dir[1024];
    sx_themes_dir(dir, sizeof dir);
    read_dir(dir, 0);
    sx_themes_system_dir(dir, sizeof dir);
    read_dir(dir, 1);
    SxWidget *imp = sx_button_new(win, _("Import…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(imp, on_import, NULL);
    SxWidget *every = sx_toggle_new(win, _("slynx's colours in other desktops too"),
                                    sx_setting_bool("session", "everywhere", 0));
    sx_widget_on_change(every, on_everywhere, NULL);
    SxWidget *top[] = { imp, every };
    form_column(f, FORM_TOP);
    form_line_left(f, top, 2);
    if (!SAVED.n)
        form_text(f, N_("Empty"));
    const char *current = sx_theme_get("theme-name");
    /* two columns, left and right in turn: its name and buttons on top, the preview under */
    for (int i = 0; i < SAVED.n; i++) {
        form_column(f, i % 2);
        if (i >= 2)
            form_gap(f);
        int in_use = current && !strcmp(current, SAVED.name[i]);
        SxWidget *use = sx_button_new(win, in_use ? _("In use") : _("Use"), in_use ? SX_BUTTON_NORMAL : SX_BUTTON_ACCENT);
        sx_widget_disable(use, in_use);
        sx_widget_on_change(use, on_use, (void *) (long) i);
        SxWidget *edit = sx_button_new(win, _("Edit"), SX_BUTTON_NORMAL);
        sx_widget_on_change(edit, on_edit, (void *) (long) i);
        SxWidget *exp = sx_button_new(win, _("Export…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(exp, on_export, (void *) (long) i);
        SxWidget *line[4] = { use, edit, exp, NULL };
        if (SAVED.system[i]) {
            line[3] = sx_label_new(win, _("comes with slynx"), SX_LABEL_DIM);
        } else {
            line[3] = SAVED.del[i] = sx_button_new(win, _("Delete"), SX_BUTTON_DANGER);
            sx_widget_on_change(SAVED.del[i], on_delete, (void *) (long) i);
        }
        form_item(f, sx_label_new(win, SAVED.name[i], SX_LABEL_BOLD), line, 4);
        SxThemeFile *tf = sx_theme_file_load(SAVED.path[i]);
        if (tf) {                           /* who made it · its line */
            char by[SX_THEME_AUTHOR_MAX * 4 + 1], about[SX_THEME_ABOUT_MAX * 4 + 1], words[700];
            const char *au = sx_theme_file_get(tf, "theme-author"), *ab = sx_theme_file_get(tf, "theme-about");
            snprintf(by, sizeof by, "%s", au ? au : "");
            snprintf(about, sizeof about, "%s", ab ? ab : "");
            sx_theme_words(by, SX_THEME_AUTHOR_MAX);
            sx_theme_words(about, SX_THEME_ABOUT_MAX);
            sx_theme_file_free(tf);
            snprintf(words, sizeof words, "%s%s%s", by, *by && *about ? " · " : "", about);
            if (*words) {
                SxWidget *wl = sx_label_new(win, words, SX_LABEL_DIM);
                form_line_left(f, &wl, 1);
            }
        }
        SxWidget *pv = sx_preview_new(win);
        sx_preview_set_file(pv, SAVED.path[i]);
        form_wide(f, pv);                   /* a screen's shape: as tall as its width wants */
    }
    form_column(f, 0);
}

/* ---- Screen: filled in screen.c ---- */
void screen_build(SysForm *f);
int screen_changed(void);
int screen_apply(SxApp *app, char *msg, int len);
void screen_revert(SxApp *app);

/* another language: this window speaks it only anew */
void language_again(void)
{
    char now[32];
    sx_language_resolved(now, sizeof now);
    const char *was = sx_language();
    if (strcmp(now, was ? was : "en"))
        sys_restart("desktop/appearance/language", "language");
}

/* Apply: the theme (fonts and all), and a changed screen */
static int apply(SysForm *f, char *msg, int len)
{
    int ok = form_theme_apply(f, msg, len);     /* the fonts: yours, not the theme's (fonts) */
    if (ok && screen_changed())
        ok = screen_apply(form_window(f)->app, msg, len);
    if (ok && workspaces_changed())
        ok = workspaces_apply(form_window(f)->app, msg, len);
    if (ok)
        ok = timezone_apply(msg, len);          /* asks for the root password, goes on by itself */
    if (ok && !timezone_busy())
        language_again();
    if (ok) {
        lang_remember();
        wall_remember();
    }
    return ok;
}
/* ---- the bar at the bottom: its settings are its own now, Programs → slynxbar ---- */
static void on_bar_page(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("desktop/programs/slynxbar");
}

/* ---- fullscreen: the window manager's own settings (~/.config/slynx/wm), not the theme's;
 * saved at once like the bar's (this tab has no Apply), the WM takes them over at once ---- */
static SxWidget *FS_DIRECT, *FS_MINIMISE;

static void on_fullscreen(SxWidget *w, void *data)
{
    (void) data;
    sx_setting_put("wm", "fullscreen-direct", sx_check_get(FS_DIRECT) ? "on" : "off");
    sx_setting_put("wm", "fullscreen-minimise", sx_check_get(FS_MINIMISE) ? "on" : "off");
    sys_status(wm_save_now(w->win->app) ? _("Saved: the window manager changes now.")
                                         : _("Couldn't write ~/.config/slynx/wm."));
}

/* snap: kept in ~/.config/slynx/touch as before; saved at once, slynx-wm reads it on that save */
static SxWidget *SNAP;

static void on_snap(SxWidget *w, void *data)
{
    (void) data;
    sx_setting_put("touch", "snap", sx_check_get(SNAP) ? "on" : "off");
    sys_status(sx_settings_save(w->win->app, "touch") ? _("Saved: the window manager changes now.")
                                                       : _("Couldn't write ~/.config/slynx/touch."));
}

/* maximised windows without their title bar: slynx-wm's own setting, saved at once */
static SxWidget *MAX_BARE;

static void on_max_bare(SxWidget *w, void *data)
{
    (void) data;
    sx_setting_put("wm", "max-hide-title", sx_check_get(MAX_BARE) ? "on" : "off");
    sys_status(wm_save_now(w->win->app) ? _("Saved: the window manager changes now.")
                                         : _("Couldn't write ~/.config/slynx/wm."));
}

/* ---- the frame rate limit: slynx-wm hands each window a budget, slynxcap (an Xorg module) holds
 * its frames back to it before they're drawn. The WM's own settings, saved at once; off unless
 * switched on ---- */
static SxWidget *CAP_ON, *CAP_FPS, *CAP_BEHIND, *CAP_GAMES;

static void on_framecap_page(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("system/framecap");          /* whether it's there, why it's built for one Xorg, how */
}

static void on_framecap(SxWidget *w, void *data)
{
    (void) data;
    char n[16];
    sx_setting_put("wm", "framecap", sx_check_get(CAP_ON) ? "on" : "off");
    snprintf(n, sizeof n, "%d", sx_slider_get(CAP_FPS));
    sx_setting_put("wm", "framecap-fps", n);
    snprintf(n, sizeof n, "%d", sx_slider_get(CAP_BEHIND));
    sx_setting_put("wm", "framecap-behind", n);
    sx_setting_put("wm", "framecap-games", sx_check_get(CAP_GAMES) ? "on" : "off");
    sys_status(wm_save_now(w->win->app) ? _("Saved: the window manager changes now.")
                                         : _("Couldn't write ~/.config/slynx/wm."));
}

static void build_screen(SysForm *f)
{
    screen_build(f);
    SxWindow *win = form_window(f);
    /* the right column: the tray and fullscreen, switches, few words */
    form_column(f, 1);
    form_heading(f, N_("Bar"));
    SxWidget *bar = sx_button_new(win, _("slynxbar settings …"), SX_BUTTON_NORMAL);
    sx_widget_on_change(bar, on_bar_page, NULL);
    form_line_left(f, &bar, 1);
    form_heading(f, N_("Windows"));
    form_slynx_only(f);                 /* and Fullscreen and Frame rate limit under it */
    SNAP = sx_toggle_new(win, _("Edge snapping"),
                         sx_setting_bool("touch", "snap", 0));
    sx_widget_on_change(SNAP, on_snap, NULL);
    form_line_left(f, &SNAP, 1);
    MAX_BARE = sx_toggle_new(win, _("Hide title bar when maximised"), sx_setting_bool("wm", "max-hide-title", 0));
    sx_widget_on_change(MAX_BARE, on_max_bare, NULL);
    form_line_left(f, &MAX_BARE, 1);
    form_heading(f, N_("Fullscreen"));
    FS_DIRECT = sx_toggle_new(win, _("Bypass compositor in fullscreen"),
                              sx_setting_bool("wm", "fullscreen-direct", sx_theme_bool("fullscreen-direct", 1)));
    sx_widget_on_change(FS_DIRECT, on_fullscreen, NULL);
    form_line_left(f, &FS_DIRECT, 1);
    form_text(f, N_("Fullscreen: no compositing, less latency"));
    FS_MINIMISE = sx_toggle_new(win, _("Minimise on focus loss"),
                                sx_setting_bool("wm", "fullscreen-minimise", sx_theme_bool("fullscreen-minimise", 1)));
    sx_widget_on_change(FS_MINIMISE, on_fullscreen, NULL);
    form_line_left(f, &FS_MINIMISE, 1);

    form_heading(f, N_("Frame rate limit"));
    int cap_major, cap_event, cap_error;   /* slynxcap, the Xorg module that does it: loaded in this Xorg? */
    int cap_loaded = XQueryExtension(win->app->dpy, "SLYNXCAP", &cap_major, &cap_event, &cap_error);
    CAP_ON = sx_toggle_new(win, _("Limit frame rate"), sx_setting_bool("wm", "framecap", 0));
    sx_widget_on_change(CAP_ON, on_framecap, NULL);
    form_line_left(f, &CAP_ON, 1);
    CAP_FPS = sx_slider_new(win, 20, 144, sx_setting_int("wm", "framecap-fps", 60, 20, 144), _("/s"));
    sx_widget_on_change(CAP_FPS, on_framecap, NULL);
    form_row(f, N_("Active window"), CAP_FPS);
    CAP_BEHIND = sx_slider_new(win, 5, 60, sx_setting_int("wm", "framecap-behind", 20, 5, 60), _("/s"));
    sx_widget_on_change(CAP_BEHIND, on_framecap, NULL);
    form_row(f, N_("Background windows"), CAP_BEHIND);
    CAP_GAMES = sx_check_new(win, _("Include games"), sx_setting_bool("wm", "framecap-games", 0));
    sx_widget_on_change(CAP_GAMES, on_framecap, NULL);
    form_line_left(f, &CAP_GAMES, 1);
    if (cap_loaded) {
        form_text(f, N_("Less heat, fewer frames"));
    } else {                            /* without the module these do nothing: greyed, your values kept */
        SxWidget *cap[] = { CAP_ON, CAP_FPS, CAP_BEHIND, CAP_GAMES };
        for (size_t i = 0; i < sizeof cap / sizeof cap[0]; i++)
            sx_widget_disable(cap[i], 1);
        form_text(f, N_("slynxcap (experimental Xorg module) not loaded"));
        SxWidget *go = sx_button_new(win, _("System → Frame rate limit"), SX_BUTTON_NORMAL);
        sx_widget_on_change(go, on_framecap_page, NULL);
        form_line_left(f, &go, 1);
    }

    form_column(f, 0);
}

static void build(SysForm *f)
{
    FORM = f;
    FORM_TOKEN = form_token(f);
    lang_remember();                    /* as the file says: the page is built from it */
    wall_remember();
    LANG_WAS_DIRTY = 0;
    HARMONY_OWN = WHEEL = ICON_RADIO[0] = COLOURS_FOLD = INFO_FOLD = NULL;   /* the last page's are gone */
    BG_RADIO[0] = BG_RADIO[1] = BG_RADIO[2] = ANGLE = NULL;
    SxWindow *win = form_window(f);
    form_theme_on_set(f, on_set);
    static const char *const TAB_NAMES[] = { N_("Themes"), N_("Edit"), N_("Fonts"), N_("Screen"), N_("Workspaces"), N_("Touch"), N_("Language & locale") };
    TAB = sys_page_tab_index(TAB_NAMES, 7, TAB - 1) + 1;     /* a link to one of them (the docs) */
    TABS = sx_tabs_new(win, TAB_NAMES, 7, TAB - 1);
    sx_widget_on_change(TABS, on_tab, NULL);
    form_header(f, TABS);           /* the tabs stay put; what's under them scrolls */
    form_tab(f, TAB_THEME);

    /* across the top: which theme, a new name if wanted, one Save */
    form_column(f, FORM_TOP);
    NAME_NOW = sx_label_new(win, "", SX_LABEL_BOLD);
    NAME_FIELD = sx_entry_new(win, "", _("a name"));
    sx_entry_chars(NAME_FIELD, 30);
    sx_entry_live(NAME_FIELD, 1);
    sx_widget_on_change(NAME_FIELD, on_name, NULL);
    SAVE_BUTTON = sx_button_new(win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(SAVE_BUTTON, on_save_any, NULL);
    SxWidget *back = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);   /* as the one at your colour */
    sx_widget_on_change(back, on_back_to_saved, NULL);
    SxWidget *dice = sx_button_new(win, "", SX_BUTTON_NORMAL);   /* a name in words, another each time */
    sx_button_set_icon(dice, "media-playlist-shuffle", N_("A name, by chance"));
    sx_widget_on_change(dice, on_dice, NULL);
    SxWidget *nl[] = { NAME_NOW, back, sx_label_new(win, _("or create new"), SX_LABEL_DIM), NAME_FIELD, dice,
                       SAVE_BUTTON };
    form_line_left(f, nl, 6);
    AUTHOR_FIELD = form_theme_text_field(f, "theme-author", N_("made by"));
    sx_entry_chars(AUTHOR_FIELD, 16);
    ABOUT_FIELD = form_theme_text_field(f, "theme-about", N_("description"));
    sx_entry_chars(ABOUT_FIELD, 36);
    SxWidget *adice = sx_button_new(win, "", SX_BUTTON_NORMAL);   /* the line in words, another each time */
    sx_button_set_icon(adice, "media-playlist-shuffle", N_("A line about it, by chance"));
    sx_widget_on_change(adice, on_about_dice, NULL);
    INFO_FOLD = sx_fold_header_new(win, _("Theme info"), 0);    /* on demand */
    sx_widget_on_change(INFO_FOLD, on_info_fold, NULL);
    form_line_left(f, &INFO_FOLD, 1);
    form_group(f, G_INFO);
    SxWidget *al[] = { AUTHOR_FIELD, ABOUT_FIELD, adice };
    form_line_left(f, al, 3);
    form_group(f, 0);

    /* the left column: where the colours come from, and the desktop */
    form_column(f, 0);
    static const char *const TONES[] = { "dark", "light" }, *const TONE_NAMES[] = { N_("Dark"), N_("Light") };
    form_theme_choice(f, N_("Tone"), "theme-tone", TONES, TONE_NAMES, 2);
    {                                   /* your colour, and ↺: everything from it again */
        SxWidget *two[2] = { NULL, NULL };
        form_theme_color_parts(f, "theme-base", two);
        HARMONY_OWN = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);
        sx_widget_on_change(HARMONY_OWN, own_reset, NULL);
        SxWidget *line[3] = { two[0], two[1], HARMONY_OWN };
        form_line(f, N_("Your colour"), line, 3);
    }

    form_heading(f, N_("Harmony"));
    {                                   /* the wheel, the harmonies beside it */
        static const char *const HARMONY_NAMES[SX_N_HARMONIES] = {
            N_("Mono"), N_("Analogous"), N_("Complementary"), N_("Split"), N_("Triadic"), N_("Tetradic"),
        };
        SxWidget *radios[SX_N_HARMONIES];
        int n = form_theme_choice_parts(f, "theme-harmony", SX_HARMONIES, HARMONY_NAMES, SX_N_HARMONIES, radios);
        WHEEL = sx_wheel_new(win);
        sx_widget_on_change(WHEEL, on_wheel, NULL);
        form_beside(f, WHEEL, radios, n);
    }

    form_heading(f, N_("Desktop"));
    form_slynx_only(f);
    {                                   /* one choice for mode and direction */
        static const char *const BG_NAMES[] = { "A", "A → B", "A → B → A" };
        for (int i = 0; i < 3; i++) {
            BG_RADIO[i] = sx_radio_new(win, BG_NAMES[i], 99, i == 0);
            sx_widget_on_change(BG_RADIO[i], on_bg, (void *) (intptr_t) i);
        }
        form_line_left(f, BG_RADIO, 3);
    }
    {                                   /* its colour, or from → to; no names needed */
        SxWidget *one[2] = { NULL, NULL }, *from[2] = { NULL, NULL }, *to[2] = { NULL, NULL };
        form_group(f, G_ONE);                   /* ↺ at the end: the theme's desktop again */
        form_theme_color_parts(f, "desktop", one);
        SxWidget *again1 = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);
        sx_widget_on_change(again1, desktop_reset, NULL);
        SxWidget *l1[3] = { one[0], one[1], again1 };
        form_line_left(f, l1, 3);
        form_group(f, G_VERT);
        form_theme_color_parts(f, "desktop", from);
        form_theme_color_parts(f, "desktop-to", to);
        SxWidget *again2 = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);
        sx_widget_on_change(again2, desktop_reset, NULL);
        SxWidget *line[6] = { from[0], from[1], sx_label_new(win, _("→"), SX_LABEL_DIM), to[0], to[1], again2 };
        form_line_left(f, line, 6);
        ANGLE = sx_slider_new(win, 0, 359, 180, "°");          /* 0 up, 90 right, 180 down */
        sx_widget_on_change(ANGLE, on_angle, NULL);
        form_row(f, N_("Angle"), ANGLE);
        form_group(f, 0);
    }
    {                                   /* the wallpaper over it: none, a picture or a slideshow; how strongly */
        static const char *const WN[] = { N_("None"), N_("Picture"), N_("Slideshow") };
        for (int k = 0; k < 3; k++) {
            WALL_RADIO[k] = sx_radio_new(win, _(WN[k]), 149, 0);
            sx_widget_on_change(WALL_RADIO[k], on_wall, (void *) (intptr_t) k);
        }
        form_group(f, G_ALL);
        form_line(f, N_("Wallpaper"), WALL_RADIO, 3);
        form_group(f, G_PIC);
        SxWidget *line[2] = { form_theme_text_field(f, "desktop-picture", N_("none")), NULL };
        line[1] = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(line[1], choose_picture, NULL);
        form_line(f, NULL, line, 2);
        form_group(f, G_SHOW);
        SxWidget *fl[2] = { form_setting_text_field(f, "wm", "slideshow-folder", N_("a folder"), ""), NULL };
        fl[1] = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(fl[1], on_show_folder, NULL);
        form_line(f, N_("Folder"), fl, 2);
        form_group(f, G_EVERY);
        form_setting_dropdown(f, N_("Change"), "wm", "slideshow-minutes", WALL_MIN, WALL_MIN_N, 5, "30");
        form_group(f, G_ALL);
        form_theme_slider(f, N_("Strength"), "desktop-picture-strength", 0, 100, "%");
        form_theme_check(f, NULL, N_("In the theme's colours"), "desktop-picture-tint");
        form_group(f, 0);
        build_monitors(f, win);
    }

    /* the right column: the theme as it looks, then the windows: tint, colours, shape; icons */
    form_column(f, 1);
    PREVIEW = sx_preview_new(win);
    form_wide(f, PREVIEW);

    form_heading(f, N_("Windows"));
    static const char *const TINTS[] = { "none", "1", "2", "3" },
                             *const TINT_NAMES[] = { N_("None (grey)"), N_("Colour 1"), N_("Colour 2"), N_("Colour 3") };
    form_theme_choice(f, N_("Tint"), "theme-tint", TINTS, TINT_NAMES, 4);
    /* the window colours: worked out by the harmony, so closed (tint and colours 1 2 3 are
     * enough for most); a click opens them */
    COLOURS_FOLD = sx_fold_header_new(win, _("Colours"), 0);
    sx_widget_on_change(COLOURS_FOLD, on_colours_fold, NULL);
    {                                   /* ↺: the colours set by hand worked out again */
        SxWidget *again = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);
        sx_widget_on_change(again, own_reset_windows, NULL);
        SxWidget *line[2] = { COLOURS_FOLD, again };
        form_line_left(f, line, 2);
    }
    form_group(f, G_COLOURS);
    {                                   /* two by two; accent and focus are your colour and colour 2 */
        static const char *const NAMES[] = { N_("Background"), N_("Dark background"), N_("Fields, lines"), N_("Text"),
                                             N_("Quieter text"), N_("Danger"), N_("Fine"), N_("Selected text") },
                                 *const VARS[] = { "background", "background-dark", "surface", "foreground",
                                                   "dim", "danger", "ok", "selection" };
        SxWidget *grid[24];
        int n = 0;
        for (int i = 0; i < 8; i++) {
            SxWidget *two[2] = { NULL, NULL };
            grid[n++] = sx_label_new(win, _(NAMES[i]), SX_LABEL_NORMAL);
            form_theme_color_parts(f, VARS[i], two);
            grid[n++] = two[0];
            grid[n++] = two[1];
        }
        form_line_left(f, grid, n);
        form_per_line(f, 6);
    }
    form_group(f, 0);
    {                                   /* two by two: Corners  Borders / Padding  Spacing */
        static const char *const NAMES[] = { N_("Corners"), N_("Borders"), N_("Padding"), N_("Spacing") },
                                 *const VARS[] = { "radius", "border-width", "padding", "spacing" };
        static const int MAX[] = { 24, 4, 24, 18 };   /* corners: up to 24, where they really show */
        SxWidget *grid[12];
        for (int i = 0; i < 4; i++) {
            grid[3 * i] = sx_label_new(win, _(NAMES[i]), SX_LABEL_NORMAL);
            grid[3 * i + 1] = i < 2 ? form_theme_number_field(f, VARS[i], 0, MAX[i]) : form_theme_pt_field(f, VARS[i], 0, MAX[i]);
            grid[3 * i + 2] = sx_label_new(win, i < 2 ? _("px") : "pt", SX_LABEL_DIM);     /* lines px, gaps as the fonts */
        }
        form_line_left(f, grid, 12);
        form_per_line(f, 6);
    }
    /* a 3D look for buttons, fields and title bars: 0 is flat (the default), more a gradient and
     * an edge in the border colour */
    form_theme_slider(f, N_("3D look"), "bevel", 0, 40, "%");
    /* the compositor's effects: part of the theme's look; off unless it switches them on */
    form_slynx_only(f);                 /* shadows, fades, the GTK theme */
    form_theme_check(f, NULL, N_("Soft shadows under windows"), "shadows");
    form_theme_check(f, NULL, N_("Windows fade in and out"), "fades");

    form_theme_dropdown(f, N_("GTK theme"), "gtk-theme", GTK_VALUES, GTK_LABELS, gtk_themes());
    form_theme_toggle(f, N_("Render slynx icons for GTK"), "gtk-icons");
    form_text(f, N_("Restart programs. KDE: Settings → Theme → slynx"));

    /* Icons: a block of its own, on the left under the desktop */
    form_column(f, 0);
    form_heading(f, N_("Icons"));
    form_theme_toggle(f, N_("Icons in title bars"), "window-icons");
    {                                   /* slynx only / with a backup / custom */
        static const char *const NAMES[] = { N_("slynx only"), N_("slynx with backup"), N_("Custom") };
        for (int i = 0; i < 3; i++) {
            ICON_RADIO[i] = sx_radio_new(win, NAMES[i], 98, i == 0);
            sx_widget_on_change(ICON_RADIO[i], on_icon_radio, (void *) (intptr_t) i);
        }
        form_line_left(f, ICON_RADIO, 3);
        icon_themes();
        ICON_PICK = sx_dropdown_new(win, ICON_LIST, N_ICONS, 0);
        sx_widget_on_change(ICON_PICK, on_icon_pick, NULL);
        ICON_PATH = sx_entry_new(win, "", _("your own: an archive's path, or drop it here"));
        sx_entry_chars(ICON_PATH, 34);
        sx_entry_paths(ICON_PATH, 0);
        SxWidget *add = sx_button_new(win, _("Add"), SX_BUTTON_NORMAL);
        sx_widget_on_change(add, on_icon_add, NULL);
        form_group(f, G_CUSTOM);
        form_line_left(f, &ICON_PICK, 1);
        SxWidget *al[2] = { ICON_PATH, add };
        form_line_left(f, al, 2);
        form_group(f, 0);
        sx_window_take_drops(win, on_drop, NULL);
    }
    {                                   /* their colours, 1 → 2 (the same twice: one); set by hand they're
                                         * yours, ↺ the theme's again */
        SxWidget *from[2] = { NULL, NULL }, *to[2] = { NULL, NULL };
        form_theme_color_parts(f, "icon-color", from);
        form_theme_color_parts(f, "icon-color-to", to);
        SxWidget *again = sx_button_new(win, _("↺"), SX_BUTTON_NORMAL);
        sx_widget_on_change(again, icons_reset, NULL);
        SxWidget *line[6] = { from[0], from[1], sx_label_new(win, _("→"), SX_LABEL_DIM), to[0], to[1], again };
        form_line(f, N_("Colours"), line, 6);
    }
    form_column(f, 0);

    form_tab(f, TAB_SAVED);
    build_saved(f);

    /* fonts: the four of the theme and how text is drawn */
    form_tab(f, TAB_FONTS);
    form_heading(f, N_("Fonts"));
    form_theme_font(f, N_("Normal"), "font");
    form_theme_font(f, N_("Headings"), "font-heading");
    {                                   /* the windows' title bars: text, buttons and icon grow together */
        static const char *const SIZES[] = { "normal", "bigger", "biggest" },
                                 *const SIZE_NAMES[] = { N_("Normal"), N_("Bigger"), N_("Biggest") };
        form_heading(f, N_("Title bars"));
        form_slynx_only(f);
        form_theme_choice(f, N_("Size"), "title-size", SIZES, SIZE_NAMES, 3);
    }
    form_column(f, 1);                  /* how it's drawn on the right */
    form_heading(f, N_("Rendering"));
    form_theme_check(f, NULL, N_("Smooth edges (antialiasing)"), "font-antialias");
    static const char *const HINT[] = { "none", "slight", "medium", "full" },
                             *const HINT_NAMES[] = { N_("None"), N_("Slight"), N_("Medium"), N_("Full") };
    form_theme_choice(f, N_("Hinting"), "font-hinting", HINT, HINT_NAMES, 4);
    static const char *const SUB[] = { "none", "rgb", "bgr", "vrgb", "vbgr" },
                             *const SUB_NAMES[] = { N_("None"), N_("RGB"), N_("BGR"), N_("Vertical RGB"), N_("Vertical BGR") };
    form_theme_choice(f, N_("Subpixel order"), "font-subpixel", SUB, SUB_NAMES, 5);
    form_theme_check(f, NULL, N_("px without the scale (bitmap fonts)"), "font-px-exact");

    /* the screen */
    form_column(f, 0);
    form_tab(f, TAB_SCREEN);
    build_screen(f);

    /* the workspaces: how many, and their tiling templates (workspaces.c) */
    form_column(f, 0);
    form_tab(f, TAB_WORKSPACES);
    workspaces_build(f);

    /* touch screens: all of it in one place */
    form_column(f, 0);
    form_tab(f, TAB_TOUCH);
    form_heading(f, N_("Touch screen"));
    form_setting_check(f, N_("Touch mode"), "touch", "mode", 0);
    form_setting_number(f, N_("Long-press"), "touch", "longpress", 200, 2000, N_("ms"), 500);
    {
        static const char *const CORNERS[] = { "bottom-right", "bottom-left" };
        static const char *const CORNER_NAMES[] = { N_("Bottom right"), N_("Bottom left") };
        form_setting_choice(f, N_("Handle"), "touch", "handle", CORNERS, CORNER_NAMES, 2, "bottom-right");
        form_slynx_only(f);             /* the handle */
    }
    form_setting_check(f, N_("Two-finger tap = middle click"), "touch", "twofinger", 1);
    form_text(f, N_("Hold: menu. Hold + move: drag. Handle: tap slynxcontrol, hold slynxbar"));

    /* the language every slynx program speaks (lib/app.c: sx_language_init; po/) */
    form_column(f, 0);
    form_tab(f, TAB_LANGUAGE);
    form_heading(f, N_("Language & locale"));
    {
        /* the locale: its formats (dates, paper, units, money, phone, address) for the whole
         * session; typed or picked from the installed ones ("Greek, Greece (el_GR.UTF-8)") */
        static char **LOCALES;
        static int N_LOCALES;
        if (!LOCALES)
            N_LOCALES = locales_installed(&LOCALES);
        /* nothing chosen: the field shows the locale you're on now (LANG), written only if changed */
        const char *sys = getenv("LANG");
        static char now[160];
        locale_label_of(sys && *sys ? sys : "C", now, sizeof now);
        SxWidget *loc = form_setting_text_field(f, "language", "locale", N_("a locale"), now);
        sx_entry_chars(loc, 46);       /* "American English, United States (en_US.UTF-8)" whole */
        form_line(f, N_("Locale"), &loc, 1);
        form_slynx_only(f);             /* the session sets it; the language under it: everywhere */
        if (N_LOCALES) {
            SxSuggest *sg = sx_suggest_new(win, (const char *const *) LOCALES, N_LOCALES);
            sx_suggest_attach(sg, loc, NULL, NULL);
        }
        /* the language: the locale's if slynx speaks it, else English; or one of them by hand */
        static char found[32][32];
        static const char *langs[36], *names[36];
        int n = 0;
        langs[n] = "auto", names[n++] = N_("As the locale (else English)");
        langs[n] = "en_GB", names[n++] = "English (UK)";
        int nf = sx_languages(found, 32);
        for (int i = 0; i < nf && n < 36; i++)
            if (strcmp(found[i], "en") && strcmp(found[i], "en_GB")) {
                langs[n] = found[i];
                names[n++] = language_name(found[i]);
            }
        form_setting_dropdown(f, N_("slynx speaks"), "language", "lang", langs, names, n, "auto");
        form_group(f, G_DATES);
        static const char *const DATES[] = { "locale", "lang" },
                                 *const DATES_NAMES[] = { N_("In the locale's language"), N_("In slynx's language") };
        form_setting_choice(f, N_("Dates"), "language", "dates", DATES, DATES_NAMES, 2, "locale");
        form_slynx_only(f);
        form_group(f, 0);
    }
    {
        SxWidget *more = sx_button_new(win, _("More languages…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(more, languages_more, NULL);
        SxWidget *imp = sx_button_new(win, _("Import…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(imp, languages_import, NULL);
        SxWidget *two[] = { more, imp };
        form_line_left(f, two, 2);
    }
    form_text(f, N_("From the next login. Import: .po, .mo"));
    timezone_build(f);
    form_tab(f, 0);
}

static void load(SysForm *f)
{
    effects_note(f, 0);                 /* the saved theme again (opened, reverted, left, saved) */
    const char *old_lang = sx_setting_get("language", "lang");
    if (old_lang && !strcmp(old_lang, "en"))
        sx_setting_put("language", "lang", "en_GB");
    form_theme_load(f);
    show_mode(f);
    work_out(f, 0);                 /* the three colours shown; the theme stays as saved */
    icons_follow(form_window(f)->app);  /* the icons' fields: the colours they're drawn in */
    form_theme_refresh(f);
    show_name();
    workspaces_revert();                /* the templates as saved */
    screen_revert(form_window(f)->app); /* the screens as they are */
    if (!timezone_busy())
        timezone_revert();
    form_show_group(f, G_DATES, languages_differ());   /* the dates' choice: only when it matters */
    form_show_tab(f, TAB);
    if (TAB == TAB_WORKSPACES)
        workspaces_shown();
    form_show_apply(f, TAB == TAB_FONTS || TAB == TAB_TOUCH || TAB == TAB_LANGUAGE || (TAB == TAB_SCREEN && (screen_changed() || form_dirty(f))) ||
                         (TAB == TAB_WORKSPACES && workspaces_changed()));
    /* millerSX's "Set as wallpaper…": its note (~/.cache/slynx/wallpaper-set, the picture's path)
     * taken: the picture set here, in the preview, for you to Save (or not) */
    char note[1024], path[1024] = "";
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (xdg && *xdg == '/')
        snprintf(note, sizeof note, "%s/slynx/wallpaper-set", xdg);
    else
        snprintf(note, sizeof note, "%s/.cache/slynx/wallpaper-set", home ? home : "");
    FILE *nf = fopen(note, "r");
    if (nf) {
        if (fgets(path, sizeof path, nf))
            path[strcspn(path, "\n")] = 0;
        fclose(nf);
        unlink(note);
    }
    if (*path && TAB == TAB_THEME && sx_pic_is_picture(path) && !sx_path_on_network(path)) {
        sx_theme_set(form_window(f)->app, "desktop-picture", path);
        form_theme_refresh(f);
        form_changed(f);
        if (PREVIEW)
            sx_widget_redraw(PREVIEW);
        const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        char msg[600];
        snprintf(msg, sizeof msg, _("%s is the desktop picture here now: Save keeps it."), base);
        sys_status(msg);
    }
}

const SysPage page_appearance = {
    .area = N_("Appearance"), .name = N_("Appearance"), .id = "desktop/appearance",
    .words = "theme themes 3d bevel raised sunken edges shadows shadow fades fade effects saved automatic custom harmony palette dark light colour color accent highlight "
             "corners radius scale desktop background gradient border padding complementary triadic analogous "
             "font fonts size bitmap terminus hinting antialiasing smoothing subpixel monospace "
             "screen monitor display resolution refresh rate xrandr dpi frame rate limit fps cap cooler steam",
    .about = "How everything looks: a theme worked out from one colour, or every colour your own; "
                "your saved themes; the fonts; the screen.",

    .build = build, .load = load, .apply = apply,
    .own_tabs = 1,
};
