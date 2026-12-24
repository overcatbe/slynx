/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A font chooser: everything needed to pick one font, for any slynx program.
 *
 *   [ family, with suggestions ] [ … ]  [ 11 ]  (•) pt  ( ) px  [ ] Bold
 *   The quick brown fox …                                   ← the sample, in that very font
 *
 * The … button (Choose a font…) opens a window to pick the family by looking, not by typing: a search, All · Monospace ·
 * Sans · Serif · Bitmap, and every family written in itself; the ones slynx's theme uses (and the one
 * chosen now) on top. A click picks, the sample shows it at the chooser's size; a double click or
 * OK takes it. Monospace is what fontconfig says; Bitmap a family with no outline font; Sans and
 * Serif go by the name ("Sans", "Serif", the usual serif families), so a family may be in neither.
 *
 * It reads and gives back a fontconfig name: "DejaVu Sans:size=11", "Terminus:pixelsize=16",
 * ":weight=bold" for bold. pt grows with the scale; px is exact pixels (crisp bitmap fonts).
 * The size is typed, and taken once it is a sensible number (6 … 72): typing "16" doesn't
 * show a 1 px font on the way. */
#define _GNU_SOURCE                     /* strcasestr */
#include "slynx.h"
#include <fontconfig/fontconfig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <X11/keysym.h>

#define MIN_SIZE 6
#define MAX_SIZE 72
/* TRANSLATORS: the font chooser's sample: a pangram of your language; keep the special letters and digits */
static const char *SAMPLE = N_("The quick brown fox jumps over the lazy dog · äöü ß € 0123456789");

struct SxFontChooser {
    char family[128];
    int size, px, bold;
    char spec[320];
    SxWidget *line[6];              /* family, …, size, pt, px, bold */
    SxWidget *family_w, *size_w, *pt_w, *px_w, *bold_w, *choose_w, *sample;
    void (*changed)(SxFontChooser *fc, void *data);
    void *data;
    struct Pick *pick;              /* the Choose… window while it is open */
};

static void changed(SxFontChooser *fc);

/* ---- Choose…: every family, each written in itself ---- */
enum { F_ALL, F_MONO, F_SANS, F_SERIF, F_BITMAP, F_N };

typedef struct {
    char *name;
    int mono, bitmap, sans, serif, in_use;
} Fam;

typedef struct Pick {
    SxFontChooser *fc;
    SxWindow *win;
    SxWidget *search, *filter[F_N], *list, *sample, *ok, *cancel, *count;
    Fam *fam;
    int n_fam;
    int *shown, n_shown;            /* indices into fam, as the list shows them */
    int filter_on;
    char picked[128];
} Pick;

static int fam_cmp(const void *a, const void *b)
{
    const Fam *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

static int name_has(const char *name, const char *word)
{
    return strcasestr(name, word) != NULL;
}

/* every family once: monospaced if fontconfig says so, bitmap if none of its files is an outline */
static void load_families(Pick *p)
{
    FcPattern *pat = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, FC_SPACING, FC_OUTLINE, (char *) NULL);
    FcFontSet *fs = FcFontList(NULL, pat, os);
    FcObjectSetDestroy(os);
    FcPatternDestroy(pat);
    p->fam = calloc(fs ? (size_t) fs->nfont + 1 : 1, sizeof *p->fam);
    int n = 0;
    for (int i = 0; fs && i < fs->nfont; i++) {
        FcChar8 *name;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &name) != FcResultMatch)
            continue;
        int spacing = 0;
        FcBool outline = FcTrue;
        FcPatternGetInteger(fs->fonts[i], FC_SPACING, 0, &spacing);
        FcPatternGetBool(fs->fonts[i], FC_OUTLINE, 0, &outline);
        int k;
        for (k = 0; k < n; k++)
            if (!strcmp(p->fam[k].name, (const char *) name))
                break;
        if (k == n) {
            p->fam[n].name = strdup((const char *) name);
            p->fam[n].bitmap = 1;   /* until an outline file says otherwise */
            n++;
        }
        if (spacing >= FC_MONO)
            p->fam[k].mono = 1;
        if (outline)
            p->fam[k].bitmap = 0;
    }
    if (fs)
        FcFontSetDestroy(fs);
    static const char *const SERIF[] = { "serif", "roman", "times", "georgia", "garamond", "bodoni", "baskerville",
                                         "palatino", "caslon", "didot", "bookman", "century", "cambria",
                                         "charter", "merriweather", "playfair", "crimson", "libertine" };
    for (int k = 0; k < n; k++) {
        const char *nm = p->fam[k].name;
        if (name_has(nm, "sans") || name_has(nm, "grotesk") || name_has(nm, "gothic"))
            p->fam[k].sans = 1;
        else
            for (size_t s = 0; s < sizeof SERIF / sizeof SERIF[0]; s++)
                if (name_has(nm, SERIF[s]))
                    p->fam[k].serif = 1;
    }
    qsort(p->fam, (size_t) n, sizeof *p->fam, fam_cmp);
    p->n_fam = n;
    /* in use: the theme's fonts and the one chosen now */
    const char *vars[] = { "font", "font-heading", "font-mono" };
    for (int k = 0; k < n; k++) {
        if (!strcasecmp(p->fam[k].name, p->fc->family))
            p->fam[k].in_use = 1;
        for (size_t v = 0; v < 3; v++) {
            const char *spec = sx_theme_get(vars[v]);
            FcPattern *fp = spec ? FcNameParse((const FcChar8 *) spec) : NULL;
            FcChar8 *f;
            if (fp && FcPatternGetString(fp, FC_FAMILY, 0, &f) == FcResultMatch && !strcasecmp((const char *) f, p->fam[k].name))
                p->fam[k].in_use = 1;
            if (fp)
                FcPatternDestroy(fp);
        }
    }
}

/* ---- the list: each row its family's name in that family ---- */
typedef struct {
    SxWidget base;
    Pick *p;
    XftFont **open;                 /* per family, opened when first drawn */
    int top, sel, rows_shown;
    int last_click_row;
    long last_click;                /* ms, for a double click */
} FontList;

static int fl_row_h(SxWidget *w)
{
    SxApp *a = w->win->app;
    return sx_font_height(a->font) * 2;
}

static XftFont *fl_font(FontList *l, int fam)
{
    if (!l->open[fam]) {
        char spec[300];
        snprintf(spec, sizeof spec, "%s:size=12", l->p->fam[fam].name);
        l->open[fam] = sx_font_open(l->base.win->app, spec);
    }
    return l->open[fam];
}

static void fl_paint(SxWidget *w, SxCanvas *c)
{
    FontList *l = (FontList *) w;
    Pick *p = l->p;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int rh = fl_row_h(w), pad = sx_space(a, SX_TO_LABEL);
    sx_rrect(c, &t->surface, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
    l->rows_shown = w->h / rh;
    if (l->top > p->n_shown - l->rows_shown)
        l->top = p->n_shown - l->rows_shown;
    if (l->top < 0)
        l->top = 0;
    sx_canvas_clip(c, w->x, w->y, w->w, w->h);
    for (int r = 0; r < l->rows_shown + 1 && l->top + r < p->n_shown; r++) {
        int fi = p->shown[l->top + r], y = w->y + r * rh;
        Fam *f = &p->fam[fi];
        if (l->top + r == l->sel) {
            XftColor tint;
            sx_color_mix(a, &t->surface, &t->accent, 26, &tint);
            sx_rrect(c, &tint, w->x + sx_pt(a, 1.5), y + sx_pt(a, 0.75), w->w - sx_pt(a, 3), rh - sx_pt(a, 1.5),
                     sx_line_px(a, t->radius));
        }
        XftFont *ff = fl_font(l, fi);
        char note[64] = "";
        if (f->in_use)
            snprintf(note, sizeof note, "%s", _("in use"));
        else if (f->mono)
            snprintf(note, sizeof note, "%s", _("monospace"));
        int nw = *note ? sx_text_width(a, a->font_small, note) + pad : 0;
        char fit[300];
        sx_text_fit(a, ff ? ff : a->font, f->name, w->w - 2 * pad - nw, fit, sizeof fit);
        sx_text(c, ff ? ff : a->font, &t->fg, w->x + pad, y + (rh - sx_font_height(ff ? ff : a->font)) / 2, fit);
        if (*note)
            sx_text(c, a->font_small, &t->dim, w->x + w->w - pad - nw + pad, y + (rh - sx_font_height(a->font_small)) / 2,
                    note);
    }
    sx_canvas_unclip(c);
}

static void pick_take(Pick *p);
static void pick_choose_row(Pick *p, int row);

static void fl_press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    FontList *l = (FontList *) w;
    if (button != Button1)
        return;
    int row = l->top + y / fl_row_h(w);
    if (row < 0 || row >= l->p->n_shown)
        return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long now = ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
    int twice = row == l->last_click_row && now - l->last_click < 400;
    l->last_click_row = row;
    l->last_click = now;
    pick_choose_row(l->p, row);
    if (twice)
        pick_take(l->p);
}

static int fl_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    FontList *l = (FontList *) w;
    int max = l->p->n_shown - l->rows_shown;
    if ((dir < 0 && l->top <= 0) || (dir > 0 && l->top >= max))
        return 0;
    l->top += 3 * dir;
    sx_widget_redraw(w);
    return 1;
}

static int fl_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    FontList *l = (FontList *) w;
    int step = ks == XK_Down ? 1 : ks == XK_Up ? -1 : ks == XK_Page_Down ? l->rows_shown : ks == XK_Page_Up ? -l->rows_shown : 0;
    if (ks == XK_Return || ks == XK_KP_Enter) {
        pick_take(l->p);
        return 1;
    }
    if (!step)
        return 0;
    int row = l->sel + step;
    if (row < 0)
        row = 0;
    if (row >= l->p->n_shown)
        row = l->p->n_shown - 1;
    pick_choose_row(l->p, row);
    return 1;
}

static void fl_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 225);
    *height = fl_row_h(w) * 10;
}

static void fl_destroy(SxWidget *w)
{
    FontList *l = (FontList *) w;
    for (int i = 0; i < l->p->n_fam; i++)
        if (l->open[i])
            XftFontClose(w->win->app->dpy, l->open[i]);
    free(l->open);
}

static const SxClass FONTLIST = { .name = "fontlist", .paint = fl_paint, .size = fl_size, .press = fl_press,
                                  .key = fl_key, .scroll = fl_scroll, .destroy = fl_destroy };

static SxWidget *fontlist_new(SxWindow *win, Pick *p)
{
    FontList *l = calloc(1, sizeof *l);
    l->base.cls = &FONTLIST;
    l->base.visible = l->base.focusable = 1;
    l->p = p;
    l->open = calloc((size_t) p->n_fam + 1, sizeof *l->open);
    l->sel = l->last_click_row = -1;
    sx_window_add(win, &l->base);
    return &l->base;
}

/* ---- the window ---- */
static int fam_passes(Pick *p, Fam *f, const char *find)
{
    if (*find && !sx_fold_contains(f->name, find))
        return 0;
    switch (p->filter_on) {
    case F_MONO:   return f->mono;
    case F_SANS:   return f->sans && !f->mono;
    case F_SERIF:  return f->serif && !f->mono;
    case F_BITMAP: return f->bitmap;
    default:       return 1;
    }
}

/* what the list shows now: the ones in use first (All, nothing searched), then A–Z */
static void pick_refill(Pick *p)
{
    const char *find = sx_entry_get(p->search);
    p->n_shown = 0;
    if (p->filter_on == F_ALL && !*find)
        for (int i = 0; i < p->n_fam; i++)
            if (p->fam[i].in_use)
                p->shown[p->n_shown++] = i;
    for (int i = 0; i < p->n_fam; i++)
        if (fam_passes(p, &p->fam[i], find) && !(p->filter_on == F_ALL && !*find && p->fam[i].in_use))
            p->shown[p->n_shown++] = i;
    FontList *l = (FontList *) p->list;
    l->sel = -1;
    for (int r = 0; r < p->n_shown; r++)
        if (!strcmp(p->fam[p->shown[r]].name, p->picked)) {
            l->sel = r;
            break;
        }
    l->top = 0;
    char n[64];
    snprintf(n, sizeof n, ngettext("%d font", "%d fonts", (unsigned long) p->n_shown), p->n_shown);
    sx_label_set(p->count, n);
    sx_widget_redraw(p->list);
}

static void pick_sample(Pick *p)
{
    char spec[400];
    snprintf(spec, sizeof spec, "%s:%s=%d%s", p->picked, p->fc->px ? "pixelsize" : "size", p->fc->size,
             p->fc->bold ? ":weight=bold" : "");
    sx_sample_set_font(p->sample, spec);
    sx_widget_disable(p->ok, !*p->picked);
}

static void pick_choose_row(Pick *p, int row)
{
    FontList *l = (FontList *) p->list;
    if (row < 0 || row >= p->n_shown)
        return;
    l->sel = row;
    if (row < l->top)
        l->top = row;
    else if (l->rows_shown > 0 && row >= l->top + l->rows_shown)
        l->top = row - l->rows_shown + 1;
    snprintf(p->picked, sizeof p->picked, "%s", p->fam[p->shown[row]].name);
    pick_sample(p);
    sx_widget_redraw(p->list);
}

/* OK: the family into the chooser, and the window goes */
static void pick_take(Pick *p)
{
    if (!*p->picked)
        return;
    SxFontChooser *fc = p->fc;
    snprintf(fc->family, sizeof fc->family, "%s", p->picked);
    sx_entry_set(fc->family_w, fc->family);
    changed(fc);
    sx_window_close(p->win);
}

static void on_pick_ok(SxWidget *w, void *data)
{
    (void) w;
    pick_take(data);
}

static void on_pick_cancel(SxWidget *w, void *data)
{
    (void) w;
    sx_window_close(((Pick *) data)->win);
}

static void on_pick_search(SxWidget *w, void *data)
{
    (void) w;
    pick_refill(data);
}

static void on_pick_filter(SxWidget *w, void *data)
{
    Pick *p = data;
    if (!sx_check_get(w))
        return;
    for (int i = 0; i < F_N; i++)
        if (p->filter[i] == w)
            p->filter_on = i;
    pick_refill(p);
}

static void pick_layout(SxWindow *w, void *data)
{
    Pick *p = data;
    SxApp *a = w->app;
    int pad = sx_pt(a, 12), gap = sx_pt(a, 6), ch = sx_control_height(a), bw, bh;
    int y = pad, inner = w->w - 2 * pad;
    sx_widget_place(p->search, pad, y, inner, ch);
    y += ch + gap;
    int x = pad;
    for (int i = 0; i < F_N; i++) {
        sx_widget_size(p->filter[i], &bw, &bh);
        sx_widget_place(p->filter[i], x, y, bw, ch);
        x += bw + gap;
    }
    y += ch + gap;
    int sh = sx_font_height(a->font) * 3, bottom = w->h - pad - ch;
    int lh = bottom - gap - sh - gap - y;
    sx_widget_place(p->list, pad, y, inner, lh);
    y += lh + gap;
    sx_widget_place(p->sample, pad, y, inner, sh);
    sx_widget_size(p->ok, &bw, &bh);
    sx_widget_place(p->ok, w->w - pad - bw, bottom, bw, ch);
    int cx = w->w - pad - bw - gap;
    sx_widget_size(p->cancel, &bw, &bh);
    sx_widget_place(p->cancel, cx - bw, bottom, bw, ch);
    sx_widget_place(p->count, pad, bottom, cx - bw - 2 * pad, ch);
}

static void pick_gone(SxWindow *w, void *data)
{
    (void) w;
    Pick *p = data;
    p->fc->pick = NULL;
    for (int i = 0; i < p->n_fam; i++)
        free(p->fam[i].name);
    free(p->fam);
    free(p->shown);
    free(p);
}

static void on_choose(SxWidget *w, void *data)
{
    SxFontChooser *fc = data;
    if (fc->pick) {                 /* open already: to the front */
        sx_window_present(fc->pick->win);
        return;
    }
    Pick *p = calloc(1, sizeof *p);
    p->fc = fc;
    fc->pick = p;
    load_families(p);
    p->shown = calloc((size_t) p->n_fam * 2 + 1, sizeof *p->shown);
    snprintf(p->picked, sizeof p->picked, "%s", fc->family);
    p->win = sx_window_new(w->win->app, _("Choose a font"), 420, 465, 315, 315, NULL, NULL, p);
    p->search = sx_entry_new(p->win, "", _("Find a font…"));
    sx_entry_search(p->search, 1);
    sx_entry_live(p->search, 1);
    sx_widget_on_change(p->search, on_pick_search, p);
    static const char *const NAMES[F_N] = { N_("All"), N_("Monospace"), N_("Sans"), N_("Serif"), N_("Bitmap") };
    static int group = 3000;
    for (int i = 0; i < F_N; i++) {
        p->filter[i] = sx_radio_new(p->win, _(NAMES[i]), group, i == F_ALL);
        sx_widget_on_change(p->filter[i], on_pick_filter, p);
    }
    group++;
    p->list = fontlist_new(p->win, p);
    p->sample = sx_sample_new(p->win, _(SAMPLE));
    p->count = sx_label_new(p->win, "", SX_LABEL_DIM);
    p->cancel = sx_button_new(p->win, _("Cancel"), SX_BUTTON_NORMAL);
    p->ok = sx_button_new(p->win, _("OK"), SX_BUTTON_ACCENT);
    sx_widget_on_change(p->cancel, on_pick_cancel, p);
    sx_widget_on_change(p->ok, on_pick_ok, p);
    p->win->on_destroy = pick_gone;
    p->win->layout = pick_layout;
    pick_refill(p);
    pick_sample(p);
    sx_window_relayout(p->win);
    sx_window_focus(p->win, p->search);
}

/* ---- the name ---- */
static void parse(SxFontChooser *fc, const char *spec)
{
    snprintf(fc->family, sizeof fc->family, "sans-serif");
    fc->size = 11, fc->px = 0, fc->bold = 0;
    FcPattern *p = spec ? FcNameParse((const FcChar8 *) spec) : NULL;
    if (!p)
        return;
    FcChar8 *s;
    double d;
    int wt;
    if (FcPatternGetString(p, FC_FAMILY, 0, &s) == FcResultMatch)
        snprintf(fc->family, sizeof fc->family, "%s", (const char *) s);
    if (FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &d) == FcResultMatch) {
        fc->px = 1;
        fc->size = (int) (d + 0.5);
    } else if (FcPatternGetDouble(p, FC_SIZE, 0, &d) == FcResultMatch) {
        fc->size = (int) (d + 0.5);
    }
    if (FcPatternGetInteger(p, FC_WEIGHT, 0, &wt) == FcResultMatch && wt >= FC_WEIGHT_BOLD)
        fc->bold = 1;
    if (FcPatternGetString(p, FC_STYLE, 0, &s) == FcResultMatch && strcasestr((const char *) s, "bold"))
        fc->bold = 1;
    FcPatternDestroy(p);
}

/* back into a name; characters that mean something in a fontconfig name get a backslash */
static void unparse(SxFontChooser *fc)
{
    char fam[260];
    size_t k = 0;
    for (const char *s = fc->family; *s && k + 2 < sizeof fam; s++) {
        if (strchr("\\-:,", *s))
            fam[k++] = '\\';
        fam[k++] = *s;
    }
    fam[k] = 0;
    snprintf(fc->spec, sizeof fc->spec, "%s:%s=%d%s", fam, fc->px ? "pixelsize" : "size", fc->size,
             fc->bold ? ":weight=bold" : "");
}

static void show_size(SxFontChooser *fc)
{
    char n[16];
    snprintf(n, sizeof n, "%d", fc->size);
    sx_entry_set(fc->size_w, n);
}

static void changed(SxFontChooser *fc)
{
    unparse(fc);
    sx_sample_set_font(fc->sample, fc->spec);
    if (fc->changed)
        fc->changed(fc, fc->data);
}

/* ---- the controls ---- */
static void on_family(SxWidget *entry, const char *word, void *data)
{
    (void) entry;
    SxFontChooser *fc = data;
    if (!strcmp(fc->family, word))
        return;
    snprintf(fc->family, sizeof fc->family, "%s", word);
    changed(fc);
}

static void on_size(SxWidget *w, void *data)
{
    SxFontChooser *fc = data;
    int v = atoi(sx_entry_get(w));
    if (v < MIN_SIZE || v > MAX_SIZE || v == fc->size)
        return;                     /* not a size yet (or the same): wait for more */
    fc->size = v;
    changed(fc);
}

/* points ↔ pixels: the same size on a 96 dpi screen (1 pt = 4/3 px) */
static void on_unit(SxWidget *w, void *data)
{
    SxFontChooser *fc = data;
    if (!sx_check_get(w))
        return;
    int px = w == fc->px_w;
    if (px == fc->px)
        return;
    fc->size = px ? (fc->size * 4 + 1) / 3 : (fc->size * 3 + 2) / 4;
    fc->px = px;
    show_size(fc);
    changed(fc);
}

static void on_bold(SxWidget *w, void *data)
{
    SxFontChooser *fc = data;
    fc->bold = sx_check_get(w);
    changed(fc);
}

/* ---- for programs ---- */
SxFontChooser *sx_font_chooser_new(SxWindow *win, SxSuggest *families,
                                   void (*cb)(SxFontChooser *fc, void *data), void *data)
{
    static int group = 1000;        /* each chooser's pt/px are a radio group of their own */
    SxFontChooser *fc = calloc(1, sizeof *fc);
    fc->changed = cb;
    fc->data = data;
    fc->family_w = sx_entry_new(win, "", _("type a part of the name"));
    sx_entry_chars(fc->family_w, 16);    /* the whole line fits beside its label, … and Bold too */
    fc->size_w = sx_entry_new(win, "", "");
    sx_entry_chars(fc->size_w, 3);
    sx_entry_spin(fc->size_w, MIN_SIZE, MAX_SIZE);
    sx_entry_live(fc->size_w, 1);
    fc->pt_w = sx_radio_new(win, "pt", group, 1);
    fc->px_w = sx_radio_new(win, "px", group, 0);
    group++;
    fc->bold_w = sx_check_new(win, _("Bold"), 0);
    fc->choose_w = sx_button_new(win, "…", SX_BUTTON_NORMAL);     /* narrow, beside the name */
    sx_widget_tip(fc->choose_w, _("Choose a font…"));
    sx_widget_on_change(fc->choose_w, on_choose, fc);
    fc->sample = sx_sample_new(win, _(SAMPLE));
    if (families)
        sx_suggest_attach(families, fc->family_w, on_family, fc);
    else
        sx_entry_live(fc->family_w, 0);
    sx_widget_on_change(fc->size_w, on_size, fc);
    sx_widget_on_change(fc->pt_w, on_unit, fc);
    sx_widget_on_change(fc->px_w, on_unit, fc);
    sx_widget_on_change(fc->bold_w, on_bold, fc);
    SxWidget *line[6] = { fc->family_w, fc->choose_w, fc->size_w, fc->pt_w, fc->px_w, fc->bold_w };
    memcpy(fc->line, line, sizeof line);
    sx_font_chooser_set(fc, "sans-serif:size=11");
    return fc;
}

void sx_font_chooser_set(SxFontChooser *fc, const char *spec)
{
    parse(fc, spec);
    unparse(fc);
    sx_entry_set(fc->family_w, fc->family);
    show_size(fc);
    sx_check_set(fc->pt_w, !fc->px);
    sx_check_set(fc->px_w, fc->px);
    sx_check_set(fc->bold_w, fc->bold);
    sx_sample_set_font(fc->sample, fc->spec);
}

/* its own data; the widgets go with their window */
void sx_font_chooser_free(SxFontChooser *fc)
{
    free(fc);
}

const char *sx_font_chooser_get(SxFontChooser *fc)
{
    return fc->spec;
}

int sx_font_chooser_widgets(SxFontChooser *fc, SxWidget ***line, SxWidget **sample)
{
    if (line)
        *line = fc->line;
    if (sample)
        *sample = fc->sample;
    return 6;
}

void sx_font_chooser_refresh(SxFontChooser *fc)
{
    sx_sample_set_font(fc->sample, fc->spec);
}
