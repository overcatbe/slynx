/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Documentation → Icons, About slynx; the programs' icons and names in two colours other pages show; and Change icon…
 * (slynxsys --icon). The Handbook itself is in handbook.c. */
#include "../sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>

typedef struct {
    SxWidget base;
    char name[64];
    double pt;
    SxImage *im;
} ProgIcon;

static void prog_icon_paint(SxWidget *w, SxCanvas *c)
{
    ProgIcon *p = (ProgIcon *) w;
    SxApp *a = w->win->app;
    int sz = sx_pt(a, p->pt);
    if (!p->im)
        p->im = sx_icon_load_ours(a, p->name, sz);
    if (!p->im) {                       /* no icon of its own yet: its letter */
        char letter[2];
        p->im = sx_icon_letter(a, p->name + (strncmp(p->name, "slynx", 5) ? 0 : 5), sz, letter);
    }
    sx_image_draw(c, p->im, w->x, w->y, sz, sz);
}

static void prog_icon_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_pt(w->win->app, ((ProgIcon *) w)->pt);
}

static void prog_icon_destroy(SxWidget *w)
{
    sx_image_free(((ProgIcon *) w)->im);
}

static const SxClass PROG_ICON = { .name = "program icon", .paint = prog_icon_paint, .size = prog_icon_size,
                                   .destroy = prog_icon_destroy };

static SxWidget *prog_icon(SxWindow *win, const char *name, double pt)
{
    ProgIcon *p = calloc(1, sizeof *p);
    p->base.cls = &PROG_ICON;
    p->base.visible = 1;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pt = pt;
    sx_window_add(win, &p->base);
    return &p->base;
}

SxWidget *sys_icon_new(SxWindow *win, const char *name, double pt)
{
    return prog_icon(win, name, pt);
}


typedef struct {
    SxWidget base;
    char name[64];
    int plain;                          /* sys_name_new: not a program's name: all of it plain */
} ProgName;

static int name_split(const char *n)    /* where its own part starts ("slynxterm" → 5, "millerSX" → 6) */
{
    int k = sx_brand_split(n);
    return k > 0 ? k : 0;
}

static void prog_name_paint(SxWidget *w, SxCanvas *c)
{
    ProgName *p = (ProgName *) w;
    SxApp *a = w->win->app;
    XftFont *f = a->font_heading ? a->font_heading : a->font_bold;
    int k = name_split(p->name), y = w->y + (w->h - sx_font_height(f)) / 2;
    if (p->plain)                       /* "Clock/slynxcal": the part after the last / */
        k = p->plain < 0 ? (int) strlen(p->name) : p->plain;
    sx_text_n(c, f, &a->theme.fg, w->x, y, p->name, k);
    sx_text(c, f, &a->theme.accent, w->x + sx_text_width_n(a, f, p->name, k), y, p->name + k);
}

static void prog_name_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    XftFont *f = a->font_heading ? a->font_heading : a->font_bold;
    *width = sx_text_width(a, f, ((ProgName *) w)->name);
    *height = sx_font_height(f);
}

static const SxClass PROG_NAME = { .name = "program name", .paint = prog_name_paint, .size = prog_name_size };

static SxWidget *prog_name(SxWindow *win, const char *name)
{
    ProgName *p = calloc(1, sizeof *p);
    p->base.cls = &PROG_NAME;
    p->base.visible = 1;
    snprintf(p->name, sizeof p->name, "%s", name);
    sx_window_add(win, &p->base);
    return &p->base;
}

SxWidget *sys_name_new(SxWindow *win, const char *name)
{
    SxWidget *w = prog_name(win, name);
    const char *s = strrchr(name, '/'), *own = s ? s + 1 : name;
    int k = sx_brand_split(own);
    ((ProgName *) w)->plain = k > 0 ? (int) (own - name) + k : -1;
    return w;
}

/* ---- Icons: slynx's own icon theme, every icon with its name ----
 * Read from the installed theme (share/icons/slynx), or data/icons/slynx beside SLYNX_DOCDIR (the source's handbook/)
 * when trying from the source. A grid of a fixed number of columns, so its height doesn't depend
 * on the width; names too long for a cell are cut in the middle. */

#define ICON_COLS 6

typedef struct {
    SxWidget base;
    int n;
    char **names;
    SxImage **img;
    void (*pick)(const char *name);     /* to choose one (Change icon…); NULL: only to look at */
    const char *now;                    /* the one chosen now, or NULL */
    int at;                             /* the one under the mouse, or the keyboard's; -1 none */
} IconGrid;

static int icon_cell_h(SxApp *a)
{
    XftFont *small = a->font_small ? a->font_small : a->font;
    return sx_pt(a, 24) + sx_font_height(small) + 3 * sx_space(a, SX_ROW);
}

static void grid_paint(SxWidget *w, SxCanvas *c)
{
    IconGrid *g = (IconGrid *) w;
    SxApp *a = w->win->app;
    XftFont *small = a->font_small ? a->font_small : a->font;
    int cw = w->w / ICON_COLS, ch = icon_cell_h(a), px = sx_pt(a, 24), sp = sx_space(a, SX_ROW);
    for (int i = 0; i < g->n; i++) {
        int x = w->x + (i % ICON_COLS) * cw, y = w->y + (i / ICON_COLS) * ch;
        int chosen = g->now && !strcmp(g->now, g->names[i]), at = g->pick && i == g->at && (w->hover || w->focus);
        if (at)
            sx_rrect(c, &a->theme.surface, x, y, cw, ch, sx_line_px(a, a->theme.radius));
        if (chosen || (at && w->focus))
            sx_rrect_border(c, at ? &a->theme.surface : &a->theme.bg, chosen ? &a->theme.accent : &a->theme.focus, x, y,
                            cw, ch, sx_line_px(a, a->theme.radius), sx_pt(a, 1.5));
        if (g->img[i])
            sx_image_draw(c, g->img[i], x + (cw - px) / 2, y + sp, px, px);
        char fit[256];
        sx_text_fit_middle(a, small, g->names[i], cw - 2 * sp > 1 ? cw - 2 * sp : 1, fit, sizeof fit);
        sx_text(c, small, &a->theme.dim, x + (cw - sx_text_width(a, small, fit)) / 2, y + 2 * sp + px, fit);
    }
}

static void grid_size(SxWidget *w, int *width, int *height)
{
    IconGrid *g = (IconGrid *) w;
    *width = sx_pt(w->win->app, 450);
    *height = (g->n + ICON_COLS - 1) / ICON_COLS * icon_cell_h(w->win->app);
}

static void grid_destroy(SxWidget *w)
{
    IconGrid *g = (IconGrid *) w;
    for (int i = 0; i < g->n; i++) {
        free(g->names[i]);
        if (g->img[i])
            sx_image_free(g->img[i]);
    }
    free(g->names);
    free(g->img);
}

/* the icon at x, y (inside the grid), -1 none */
static int grid_at(IconGrid *g, int x, int y)
{
    int cw = g->base.w / ICON_COLS, ch = icon_cell_h(g->base.win->app);
    if (x < 0 || y < 0 || cw < 1 || x / cw >= ICON_COLS)
        return -1;
    int i = y / ch * ICON_COLS + x / cw;
    return i < g->n ? i : -1;
}

static void grid_motion(SxWidget *w, int x, int y)
{
    IconGrid *g = (IconGrid *) w;
    int at = grid_at(g, x, y);
    if (g->pick && at != g->at) {
        g->at = at;
        sx_widget_redraw(w);
    }
}

static void grid_press(SxWidget *w, int x, int y, int button)
{
    IconGrid *g = (IconGrid *) w;
    int at = grid_at(g, x, y);
    if (g->pick && button == Button1 && at >= 0)
        g->pick(g->names[at]);
}

static int grid_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    IconGrid *g = (IconGrid *) w;
    if (!g->pick)
        return 0;
    int at = g->at < 0 ? 0 : g->at;
    if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
        g->pick(g->names[at]);
        return 1;
    }
    int to = ks == XK_Right ? at + 1 : ks == XK_Left ? at - 1 : ks == XK_Down ? at + ICON_COLS
           : ks == XK_Up ? at - ICON_COLS : -2;
    if (to == -2)
        return 0;
    if (g->at < 0)                      /* the first key: the first icon, no step yet */
        to = 0;
    if (to >= 0 && to < g->n)
        g->at = to;
    sx_widget_redraw(w);
    return 1;
}

static const SxClass ICON_GRID = { .name = "icon grid", .paint = grid_paint, .size = grid_size, .press = grid_press,
                                   .motion = grid_motion, .key = grid_key, .destroy = grid_destroy };

static int svg_only(const struct dirent *d)
{
    const char *dot = strrchr(d->d_name, '.');
    return d->d_name[0] != '.' && dot && !strcmp(dot, ".svg");
}

/* name starts with one of "a-|b-" (NULL: any) */
static int has_prefix(const char *name, const char *prefixes)
{
    if (!prefixes)
        return 1;
    for (const char *p = prefixes; *p;) {
        size_t l = strcspn(p, "|");
        if (!strncmp(name, p, l))
            return 1;
        p += l + (p[l] == '|');
    }
    return 0;
}

/* the icons of one folder of the theme (apps, places …), sorted by name, only those starting with one
 * of prefixes (NULL: all); NULL when there are none */
static SxWidget *icon_grid(SxWindow *win, const char *theme_dir, const char *sub, const char *prefixes)
{
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/scalable/%s", theme_dir, sub);
    struct dirent **list;
    int n = scandir(dir, &list, svg_only, alphasort);
    if (n <= 0)
        return NULL;
    IconGrid *g = calloc(1, sizeof *g);
    g->names = calloc((size_t) n, sizeof *g->names);
    g->img = calloc((size_t) n, sizeof *g->img);
    int k = 0;
    for (int i = 0; i < n; i++) {
        char path[1600];
        snprintf(path, sizeof path, "%s/%s", dir, list[i]->d_name);
        *strrchr(list[i]->d_name, '.') = 0;
        if (has_prefix(list[i]->d_name, prefixes)) {
            g->img[k] = sx_image_load(win->app, path, sx_pt(win->app, 24));
            g->names[k++] = strdup(list[i]->d_name);
        }
        free(list[i]);
    }
    free(list);
    if (!k) {
        free(g->names), free(g->img), free(g);
        return NULL;
    }
    g->n = k;
    g->at = -1;
    g->base.cls = &ICON_GRID;
    g->base.visible = 1;
    sx_window_add(win, &g->base);
    return &g->base;
}

/* every icon, part by part; pick: called with the one clicked (NULL: only to look at) */
static void icon_parts(SysForm *f, void (*pick)(const char *name), const char *now)
{
    const char *doc = getenv("SLYNX_DOCDIR");
    char theme[1100];
    if (doc && *doc)
        snprintf(theme, sizeof theme, "%s/../data/icons/slynx", doc);
    else
        snprintf(theme, sizeof theme, "%s/../icons/slynx", SLYNX_DATADIR);
    /* every folder of the theme; categories/ in the groups of Your menu's Icon… (tools/icons/draw.py) */
    static const char *const PARTS[][3] = {
        { "apps", N_("Programs"), NULL }, { "places", N_("Places"), NULL },
        { "categories", N_("Menu categories"), "applications-" }, { "categories", N_("Useful"), "cat-" },
        { "categories", N_("Funny"), "fun-" }, { "categories", N_("Weather"), "weather-" },
        { "categories", N_("Sport"), "sport-" }, { "categories", N_("Music"), "music-" },
        { "categories", N_("Nature"), "nature-" }, { "categories", N_("Animals"), "animal-" },
        { "categories", N_("Fun languages"), "lolcat-|pirate-|wizard-" }, { "categories", N_("Wienerisch"), "wien-" },
        { "categories", N_("slynxsys"), "slynxsys-" }, { "actions", N_("Actions"), NULL },
        { "status", N_("Status"), NULL }, { "mimetypes", N_("Files"), NULL }, { "emblems", N_("Emblems"), NULL },
        { "letters", N_("Letters"), NULL },
    };
    int shown = 0;
    for (size_t i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) {
        SxWidget *g = icon_grid(form_window(f), theme, PARTS[i][0], PARTS[i][2]);
        if (!g)
            continue;
        form_heading(f, PARTS[i][1]);
        ((IconGrid *) g)->pick = pick;
        ((IconGrid *) g)->now = now;
        g->focusable = pick != NULL;
        form_wide(f, g);
        shown++;
    }
    if (!shown) {
        char m[1300];
        snprintf(m, sizeof m, _("The icons aren't installed (%s)."), theme);
        form_text(f, m);
    }
}

static void build_icons(SysForm *f)
{
    form_text(f, N_("slynx's own icons, in your theme's colours. Every one is drawn on a 32 × 32 grid with "
                 "straight lines and 45° cuts; a program without one of its own shows its first letter."));
    icon_parts(f, NULL, NULL);
}

/* ---- Change icon… (a window's menu; slynxsys --icon): the same icons, one to click for a program ---- */
static struct {
    SysDialog *dlg;
    char key[2][64], now[128];          /* the program's lines in the settings (its windows' class, its
                                         * desktop file or ""), and the icon there */
} PICK;

static void icon_picked(const char *name)
{
    for (int i = 0; i < 2; i++)
        if (name && *PICK.key[i])
            sx_setting_put(SX_PROGRAM_ICONS, PICK.key[i], name);
        else if (*PICK.key[i])
            sx_setting_remove(SX_PROGRAM_ICONS, PICK.key[i]);
    if (sx_settings_save(sys_app(), SX_PROGRAM_ICONS)) {   /* and told: title bars, slynxbar, the tray */
        sys_dialog_close(PICK.dlg);
        return;
    }
    char t[200];
    snprintf(t, sizeof t, _("Couldn't save %s."), "~/.config/slynx/" SX_PROGRAM_ICONS);
    sys_dialog_status(PICK.dlg, t);
}

static void icon_as_it_comes(SxWidget *w, void *data)
{
    (void) w; (void) data;
    icon_picked(NULL);
}

void icon_window(const char *cls, const char *name, const char *id)
{
    char title[200];
    snprintf(title, sizeof title, _("Icon for “%s”"), name);
    sx_program_icon_key(cls, PICK.key[0], sizeof PICK.key[0]);
    sx_program_icon_key(id, PICK.key[1], sizeof PICK.key[1]);
    const char *now = sx_setting_get(SX_PROGRAM_ICONS, PICK.key[0]);
    snprintf(PICK.now, sizeof PICK.now, "%s", now ? now : "");
    PICK.dlg = sys_dialog_new(title, NULL, 570, 450, NULL, NULL);
    icon_parts(sys_dialog_form(PICK.dlg), icon_picked, PICK.now);
    sys_dialog_button(PICK.dlg, _("As it comes"), SX_BUTTON_NORMAL, icon_as_it_comes);
    sys_dialog_ready(PICK.dlg);         /* in the middle (slynx-wm): by the mouse, on a bar, its foot was behind it */
}

/* ---- About slynx: which slynx this is, and Copy for a bug report ---- */
static void on_copy_version(SxWidget *w, void *data)
{
    (void) data;
    char v[512];
    sx_version_text(v, sizeof v);
    sx_clip_set(w->win->app, v, 0);
    sys_status(_("Copied: paste it into your bug report."));
}

static void build_about(SysForm *f)
{
    SxWindow *win = form_window(f);
    const SxVersion *v = sx_version();
    const char *const NAMES[] = { N_("Version"), N_("Build"), N_("Built"), N_("Built on") };
    const char *const VALUES[] = { v->version, v->build, v->built, v->built_on };
    form_heading(f, "slynx");
    for (int i = 0; i < 4; i++) {
        SxWidget *l = sx_label_new(win, VALUES[i], SX_LABEL_NORMAL);
        form_line(f, NAMES[i], &l, 1);
    }
    SxWidget *copy = sx_button_new(win, _("Copy"), SX_BUTTON_NORMAL);
    sx_widget_on_change(copy, on_copy_version, NULL);
    form_line(f, NULL, &copy, 1);
    char after[64];                     /* built from git between two versions: "0.4.2-12-g82b773f" */
    int n;
    if (sscanf(v->build, "%63[0-9.]-%d-g", after, &n) == 2 && n > 0) {
        char s[200];
        snprintf(s, sizeof s, ngettext("This build is %d change after %s.", "This build is %d changes after %s.",
                                       (unsigned long) n), n, after);
        form_text(f, s);
    }
}

const SysPage page_doc_about = {
    .area = N_("Documentation"), .name = N_("About slynx"), .id = "doc/about",
    .words = "about version build release bug report copy slynx",
    .about = "Which slynx this is.",
    .build = build_about,
};

const SysPage page_doc_icons = {
    .area = N_("Documentation"), .name = N_("Icons"), .id = "doc/icons",
    .words = "help documentation icons icon theme pictures symbols programs files folders letters",
    .about = "slynx's own icons, every one with its name.",
    .build = build_icons,
};
