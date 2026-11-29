/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsvg: pull the points of a simple SVG by hand. Made for slynx's own drawings (the icons,
 * the logo): paths of straight lines, a few curves and arcs.
 *
 *   slynxsvg FILE.svg      opens it
 *   slynxsvg               a field on top: type or paste the file's path, Enter (also later: Ctrl+O)
 *   or drop an SVG on the window from a file manager (millerX, millerSX …)
 *
 * Every point of every path is a small square over the picture, on a grid of the drawing's own
 * units. Drag one with the mouse: it lands on the grid (G: whole units, halves, free). Points
 * that sit on the same spot move together, so a corner stays a corner.
 *
 *   Ctrl+S save   Ctrl+Z undo   Ctrl+Shift+Z / Ctrl+Y redo   G snap   Ctrl+Q, Ctrl+W close
 *
 * Read: M L H V C Q A Z (and the small ones, relative). H and V come back as L, relative ones as
 * absolute; everything else in the file stays exactly as it was. S and T are refused. */
#define _GNU_SOURCE
#include "slynx.h"
#include "svg/svg.h"
#include "svg/svgrast.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXP 64                         /* paths in a file */
#define UNDO 200

typedef struct {
    char op;                            /* M L C Q A Z */
    double v[7];                        /* A: rx ry rot large sweep x y; C: x1 y1 x2 y2 x y; Q: x1 y1 x y */
} Cmd;

typedef struct {
    Cmd *c;
    int n, cap;
    size_t start, end;                  /* where its d="…" text is in the file */
} Path;

typedef struct {                        /* one draggable point: which command, which pair */
    int p, c, k;                        /* path, command, index of x in v[] */
} Pt;

static SxApp *A;
static SxWindow *W;
static SxWidget *CANVAS, *SAY, *OPEN;
static char FILE_NAME[1024];
static char *TEXT;                      /* the file as it was read */
static Path P[MAXP];
static int NP;
static Pt *PTS;
static int NPTS;
static double VB[4] = { 0, 0, 32, 32 }; /* viewBox */
static int SNAP = 1;                    /* 0 free, 1 halves, 2 whole units */
static int DRAG = -1, HOVER = -1, DIRTY;
static SxImage *PIC;
static int PIC_W, PIC_H;
static double K, OX, OY;                /* screen = O + (svg - VB) * K */
static char *UNDO_STACK[UNDO], *REDO_STACK[UNDO];
static int NU, NR;

/* ---- reading -------------------------------------------------------------------------------- */
static const char *num(const char *s, double *out)
{
    while (*s && (isspace((unsigned char) *s) || *s == ','))
        s++;
    char *e;
    *out = strtod(s, &e);
    return e == s ? NULL : e;
}

static void add(Path *p, char op, const double *v, int nv)
{
    if (p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 32;
        p->c = realloc(p->c, sizeof *p->c * (size_t) p->cap);
    }
    Cmd *c = &p->c[p->n++];
    memset(c, 0, sizeof *c);
    c->op = op;
    memcpy(c->v, v, sizeof *v * (size_t) nv);
}

/* d="…" into absolute commands; 0 if it has something we don't edit */
static int parse_d(Path *p, const char *s, const char *end)
{
    double cx = 0, cy = 0, sx = 0, sy = 0;
    char op = 0;
    p->n = 0;
    while (s < end) {
        while (s < end && (isspace((unsigned char) *s) || *s == ','))
            s++;
        if (s >= end)
            break;
        if (isalpha((unsigned char) *s))
            op = *s++;
        else if (!op)
            return 0;
        int rel = islower((unsigned char) op);
        char u = (char) toupper((unsigned char) op);
        double v[7];
        const char *t = s;
        switch (u) {
        case 'Z':
            add(p, 'Z', v, 0);
            cx = sx, cy = sy;
            op = 0;
            continue;
        case 'M': case 'L':
            if (!(t = num(t, &v[0])) || !(t = num(t, &v[1])))
                return 0;
            if (rel) v[0] += cx, v[1] += cy;
            add(p, u, v, 2);
            cx = v[0], cy = v[1];
            if (u == 'M')
                sx = cx, sy = cy, op = rel ? 'l' : 'L';    /* more pairs after M are lines */
            break;
        case 'H': case 'V':
            if (!(t = num(t, &v[0])))
                return 0;
            if (u == 'H') v[1] = cy, v[0] += rel ? cx : 0;
            else v[1] = v[0] + (rel ? cy : 0), v[0] = cx;
            add(p, 'L', v, 2);
            cx = v[0], cy = v[1];
            break;
        case 'C': case 'Q': {
            int n = u == 'C' ? 6 : 4;
            for (int i = 0; i < n; i++)
                if (!(t = num(t, &v[i])))
                    return 0;
            if (rel)
                for (int i = 0; i < n; i += 2)
                    v[i] += cx, v[i + 1] += cy;
            add(p, u, v, n);
            cx = v[n - 2], cy = v[n - 1];
            break;
        }
        case 'A':
            for (int i = 0; i < 7; i++)
                if (!(t = num(t, &v[i])))
                    return 0;
            if (rel) v[5] += cx, v[6] += cy;
            add(p, 'A', v, 7);
            cx = v[5], cy = v[6];
            break;
        default:                        /* S, T: smooth curves, not ours */
            return 0;
        }
        s = t;
    }
    return 1;
}

static void list_points(void)
{
    free(PTS);
    PTS = NULL;
    NPTS = 0;
    int cap = 0;
    for (int i = 0; i < NP; i++)
        for (int j = 0; j < P[i].n; j++) {
            Cmd *c = &P[i].c[j];
            int pairs[3], np = 0;
            if (c->op == 'M' || c->op == 'L') pairs[np++] = 0;
            if (c->op == 'Q') pairs[np++] = 0, pairs[np++] = 2;
            if (c->op == 'C') pairs[np++] = 0, pairs[np++] = 2, pairs[np++] = 4;
            if (c->op == 'A') pairs[np++] = 5;
            for (int k = 0; k < np; k++) {
                if (NPTS == cap)
                    PTS = realloc(PTS, sizeof *PTS * (size_t) (cap = cap ? cap * 2 : 64));
                PTS[NPTS++] = (Pt) { i, j, pairs[k] };
            }
        }
}

static void forget(void)
{
    for (int i = 0; i < NP; i++)
        free(P[i].c);
    memset(P, 0, sizeof P);
    NP = 0;
    free(TEXT);
    TEXT = NULL;
    while (NU)
        free(UNDO_STACK[--NU]);
    while (NR)
        free(REDO_STACK[--NR]);
    VB[0] = VB[1] = 0, VB[2] = VB[3] = 32;
    DIRTY = 0, DRAG = HOVER = -1, PIC_W = 0;
}

static int load(const char *path)
{
    forget();
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) {                        /* not a file it can measure (a pipe): nothing to read */
        fclose(f);
        return 0;
    }
    TEXT = calloc(1, (size_t) n + 1);
    if (fread(TEXT, 1, (size_t) n, f) != (size_t) n) {
        fclose(f);
        return 0;
    }
    fclose(f);
    const char *vb = strstr(TEXT, "viewBox=\"");
    if (vb)
        sscanf(vb + 9, "%lf %lf %lf %lf", &VB[0], &VB[1], &VB[2], &VB[3]);
    /* every d="…" that belongs to a <path> */
    for (const char *s = TEXT; (s = strstr(s, " d=\"")) && NP < MAXP; s += 4) {
        const char *b = s + 4, *e = strchr(b, '"');
        if (!e)
            break;
        Path *p = &P[NP];
        p->start = (size_t) (b - TEXT), p->end = (size_t) (e - TEXT);
        if (!parse_d(p, b, e)) {
            fprintf(stderr, "slynxsvg: a path with curves it doesn't edit (S/T) stays as it is\n");
            continue;
        }
        NP++;
    }
    list_points();
    return 1;
}

/* ---- writing -------------------------------------------------------------------------------- */
static void put(char **o, size_t *len, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > *cap) {
        *cap = (*len + n + 1) * 2;
        *o = realloc(*o, *cap);
    }
    memcpy(*o + *len, s, n + 1);
    *len += n;
}

static void fmt(char *b, size_t n, double v)
{
    snprintf(b, n, "%.2f", v);
    char *e = b + strlen(b) - 1;        /* 3.50 → 3.5, 4.00 → 4 */
    while (*e == '0')
        *e-- = 0;
    if (*e == '.')
        *e = 0;
}

static char *d_of(const Path *p)
{
    char *o = NULL, b[48];
    size_t len = 0, cap = 0;
    put(&o, &len, &cap, "");
    for (int j = 0; j < p->n; j++) {
        const Cmd *c = &p->c[j];
        int n = c->op == 'Z' ? 0 : c->op == 'C' ? 6 : c->op == 'Q' ? 4 : c->op == 'A' ? 7 : 2;
        snprintf(b, sizeof b, "%s%c", j ? " " : "", c->op);
        put(&o, &len, &cap, b);
        for (int i = 0; i < n; i++) {
            char v[32];
            fmt(v, sizeof v, c->v[i]);
            snprintf(b, sizeof b, "%s%s", i ? " " : "", v);
            put(&o, &len, &cap, b);
        }
    }
    return o;
}

/* the file with every path's d as it is now */
static char *whole(void)
{
    char *o = NULL;
    size_t len = 0, cap = 0, at = 0;
    put(&o, &len, &cap, "");
    for (int i = 0; i < NP; i++) {
        char *seg = strndup(TEXT + at, P[i].start - at);
        put(&o, &len, &cap, seg);
        free(seg);
        char *d = d_of(&P[i]);
        put(&o, &len, &cap, d);
        free(d);
        at = P[i].end;
    }
    put(&o, &len, &cap, TEXT + at);
    return o;
}

static void say(const char *what)
{
    char s[1400];
    static const char *SN[] = { "free", "halves", "whole units" };
    const char *base = strrchr(FILE_NAME, '/');
    if (!TEXT) {
        sx_label_set(SAY, what ? what : "type or paste the path of an SVG above, Enter");
        return;
    }
    snprintf(s, sizeof s, "%s%s · %d points · snap: %s · %s", base ? base + 1 : FILE_NAME, DIRTY ? " (changed)" : "",
             NPTS, SN[SNAP], what ? what : "drag a point · G snap · Ctrl+Z undo · Ctrl+S save");
    sx_label_set(SAY, s);
}

static void save(void)
{
    if (!TEXT)
        return;
    char *o = whole();
    FILE *f = fopen(FILE_NAME, "w");
    int ok = f && fputs(o, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    free(o);
    if (ok)
        DIRTY = 0;
    say(ok ? "saved" : "couldn't save");
}

/* ---- undo: the paths' d strings, before each drag ---------------------------------------- */
static char *snapshot(void)
{
    char *o = NULL;
    size_t len = 0, cap = 0;
    put(&o, &len, &cap, "");
    for (int i = 0; i < NP; i++) {
        char *d = d_of(&P[i]);
        put(&o, &len, &cap, d);
        put(&o, &len, &cap, "\n");
        free(d);
    }
    return o;
}

static void restore(const char *s)
{
    for (int i = 0; i < NP && *s; i++) {
        const char *e = strchr(s, '\n');
        if (!e)
            break;
        parse_d(&P[i], s, e);
        s = e + 1;
    }
}

static void push(char **stack, int *n, char *s)
{
    if (*n == UNDO) {
        free(stack[0]);
        memmove(stack, stack + 1, sizeof *stack * (UNDO - 1));
        (*n)--;
    }
    stack[(*n)++] = s;
}

/* ---- drawing -------------------------------------------------------------------------------- */
static void refresh_picture(void)
{
    if (PIC)
        sx_image_free(PIC);
    PIC = NULL;
    char *o = whole();
    char h[3][8], css[512];
    sx_theme_harmony(h);
    snprintf(css, sizeof css, ".slynx-1{color:%s}.slynx-2{color:%s}.slynx-3{color:%s}", h[0], h[1], h[2]);
    nsvgSetUserCSS(css);
    NSVGimage *svg = nsvgParse(o, "px", 96.0f);
    nsvgSetUserCSS(NULL);
    free(o);
    if (!svg)
        return;
    int w = PIC_W, h2 = PIC_H;
    unsigned char *rgba = calloc((size_t) w * (size_t) h2, 4);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    if (rgba && r && svg->width > 0) {
        float s = (float) (K * VB[2] / svg->width);
        nsvgRasterize(r, svg, 0, 0, s, rgba, w, h2, w * 4);
        uint32_t *argb = malloc((size_t) w * (size_t) h2 * 4);
        for (size_t i = 0; argb && i < (size_t) w * (size_t) h2; i++)
            argb[i] = (uint32_t) rgba[i * 4 + 3] << 24 | (uint32_t) rgba[i * 4] << 16 | (uint32_t) rgba[i * 4 + 1] << 8 | rgba[i * 4 + 2];
        PIC = sx_image_new(A, argb, w, h2);
        free(argb);
    }
    nsvgDeleteRasterizer(r);
    free(rgba);
    nsvgDelete(svg);
}

static double *at(int i)
{
    return &P[PTS[i].p].c[PTS[i].c].v[PTS[i].k];
}

static void fit(SxWidget *w)
{
    double pad = sx_px(A, 24);
    double k = fmin((w->w - 2 * pad) / VB[2], (w->h - 2 * pad) / VB[3]);
    if (k < 1)
        k = 1;
    int pw = (int) (VB[2] * k), ph = (int) (VB[3] * k);
    if (fabs(k - K) > 1e-9 || pw != PIC_W || ph != PIC_H) {
        K = k, PIC_W = pw, PIC_H = ph;
        refresh_picture();
    }
    OX = w->x + (w->w - pw) / 2.0, OY = w->y + (w->h - ph) / 2.0;
}

static void canvas_paint(SxWidget *w, SxCanvas *c)
{
    SxTheme *t = &A->theme;
    sx_fill(c, &t->bg, w->x, w->y, w->w, w->h);
    if (!TEXT)
        return;
    fit(w);
    /* the grid: every unit faint, every fourth a little stronger */
    if (K >= 6)
        for (int i = 0; i <= (int) VB[2]; i++) {
            double x = OX + i * K;
            sx_line(c, i % 4 ? &t->surface : &t->border, x, OY, x, OY + VB[3] * K, 1);
        }
    if (K >= 6)
        for (int i = 0; i <= (int) VB[3]; i++) {
            double y = OY + i * K;
            sx_line(c, i % 4 ? &t->surface : &t->border, OX, y, OX + VB[2] * K, y, 1);
        }
    if (PIC)
        sx_image_draw(c, PIC, (int) OX, (int) OY, PIC_W, PIC_H);
    /* control points of curves: a thin line to them */
    for (int i = 0; i < NP; i++)
        for (int j = 1; j < P[i].n; j++) {
            Cmd *cm = &P[i].c[j], *pv = &P[i].c[j - 1];
            if (cm->op != 'Q' && cm->op != 'C')
                continue;
            double px = pv->op == 'A' ? pv->v[5] : pv->op == 'C' ? pv->v[4] : pv->op == 'Q' ? pv->v[2] : pv->v[0];
            double py = pv->op == 'A' ? pv->v[6] : pv->op == 'C' ? pv->v[5] : pv->op == 'Q' ? pv->v[3] : pv->v[1];
            sx_line(c, &t->dim, OX + (px - VB[0]) * K, OY + (py - VB[1]) * K, OX + (cm->v[0] - VB[0]) * K,
                    OY + (cm->v[1] - VB[1]) * K, 1);
        }
    int s = sx_px(A, 7);
    for (int i = 0; i < NPTS; i++) {
        double *v = at(i);
        int x = (int) (OX + (v[0] - VB[0]) * K), y = (int) (OY + (v[1] - VB[1]) * K);
        const XftColor *col = i == DRAG || i == HOVER ? &t->accent : &t->fg;
        sx_fill(c, &t->bg, x - s / 2 - 1, y - s / 2 - 1, s + 2, s + 2);
        sx_fill(c, col, x - s / 2, y - s / 2, s, s);
    }
}

static int nearest(int x, int y)
{
    if (!TEXT)
        return -1;
    int best = -1;
    double bd = sx_px(A, 9);
    for (int i = 0; i < NPTS; i++) {
        double *v = at(i);
        double dx = OX + (v[0] - VB[0]) * K - x, dy = OY + (v[1] - VB[1]) * K - y, d = hypot(dx, dy);
        if (d <= bd)
            bd = d, best = i;
    }
    return best;
}

/* the points on the same spot as point i move with it */
static double FROM_X, FROM_Y;

static void canvas_press(SxWidget *w, int x, int y, int button)
{
    if (button != 1)
        return;
    DRAG = nearest(w->x + x, w->y + y);
    if (DRAG < 0)
        return;
    push(UNDO_STACK, &NU, snapshot());
    while (NR)
        free(REDO_STACK[--NR]);
    FROM_X = at(DRAG)[0], FROM_Y = at(DRAG)[1];
    sx_widget_redraw(w);
}

static void canvas_drag(SxWidget *w, int x, int y)
{
    if (DRAG < 0)
        return;
    double sx = (w->x + x - OX) / K + VB[0], sy = (w->y + y - OY) / K + VB[1];
    double g = SNAP == 2 ? 1 : SNAP == 1 ? 0.5 : 0;
    if (g)
        sx = round(sx / g) * g, sy = round(sy / g) * g;
    double *d = at(DRAG);
    double ox = d[0], oy = d[1];
    for (int i = 0; i < NPTS; i++) {
        double *v = at(i);
        if (fabs(v[0] - ox) < 1e-6 && fabs(v[1] - oy) < 1e-6)
            v[0] = sx, v[1] = sy;
    }
    DIRTY = 1;
    refresh_picture();
    say(NULL);
    sx_widget_redraw(w);
}

static void canvas_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    if (DRAG >= 0 && fabs(at(DRAG)[0] - FROM_X) < 1e-9 && fabs(at(DRAG)[1] - FROM_Y) < 1e-9)
        free(UNDO_STACK[--NU]);         /* clicked without moving: nothing to undo */
    DRAG = -1;
    sx_widget_redraw(w);
}

static void canvas_motion(SxWidget *w, int x, int y)
{
    int h = nearest(w->x + x, w->y + y);
    if (h != HOVER) {
        HOVER = h;
        sx_widget_redraw(w);
    }
}

static void step(char **from, int *nf, char **to, int *nt)
{
    if (!*nf)
        return;
    push(to, nt, snapshot());
    char *s = from[--*nf];
    restore(s);
    free(s);
    DIRTY = 1;
    refresh_picture();
    say(NULL);
    sx_widget_redraw(CANVAS);
}

static void sx_window_set_title_for_file(void)
{
    char title[1100];
    const char *base = strrchr(FILE_NAME, '/');
    snprintf(title, sizeof title, "%s%sslynxsvg", TEXT ? (base ? base + 1 : FILE_NAME) : "", TEXT ? " - " : "");
    sx_set_title(A, W->win, title);
}

static void open_path(const char *given)
{
    char path[1024];
    snprintf(path, sizeof path, "%s", given);
    if (path[0] == '~' && getenv("HOME")) {
        char full[1024];
        snprintf(full, sizeof full, "%s%s", getenv("HOME"), path + 1);
        snprintf(path, sizeof path, "%s", full);
    }
    if (!*path)
        return;
    if (!load(path)) {
        sx_label_set(SAY, "can't read that file");
        return;
    }
    snprintf(FILE_NAME, sizeof FILE_NAME, "%s", path);
    sx_widget_show(OPEN, 0);
    sx_window_relayout(W);
    say(NULL);
    sx_window_set_title_for_file();
    sx_widget_redraw(CANVAS);
}

static void open_file(SxWidget *e, void *data)
{
    (void) data;
    open_path(sx_entry_get(e));
}

static void dropped(SxWindow *w, char **paths, int n, void *data)
{
    (void) w; (void) n; (void) data;
    open_path(paths[0]);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) data;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    if (ctrl && (ks == XK_s || ks == XK_S)) {
        save();
        return 1;
    }
    if (ctrl && ((ks == XK_z && !shift) || (ks == XK_Z && !shift))) {
        step(UNDO_STACK, &NU, REDO_STACK, &NR);
        return 1;
    }
    if (ctrl && (ks == XK_y || ks == XK_Y || ((ks == XK_z || ks == XK_Z) && shift))) {
        step(REDO_STACK, &NR, UNDO_STACK, &NU);
        return 1;
    }
    if (ctrl && (ks == XK_q || ks == XK_Q || ks == XK_w || ks == XK_W)) {
        A->quit = 1;
        return 1;
    }
    if (ctrl && (ks == XK_o || ks == XK_O)) {
        sx_widget_show(OPEN, 1);
        sx_window_relayout(W);
        sx_window_focus(W, OPEN);
        return 1;
    }
    if (!ctrl && (ks == XK_g || ks == XK_G) && !(OPEN && OPEN->visible)) {
        SNAP = (SNAP + 1) % 3;
        say(NULL);
        return 1;
    }
    return 0;
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    if (!CANVAS || !SAY || !OPEN)       /* sx_window_new lays out before the widgets exist */
        return;
    int lh = sx_font_height(A->font_small) + sx_px(A, 10), pad = sx_px(A, 10), top = 0;
    if (OPEN->visible) {
        top = sx_control_height(A) + 2 * pad;
        sx_widget_place(OPEN, pad, pad, w->w - 2 * pad, sx_control_height(A));
    }
    sx_widget_place(CANVAS, 0, top, w->w, w->h - lh - top);
    sx_widget_place(SAY, pad, w->h - lh + sx_px(A, 4), w->w - 2 * pad, lh - sx_px(A, 6));
}

static const SxClass CANVAS_CLASS = { .name = "svg canvas", .paint = canvas_paint, .press = canvas_press,
                                      .drag = canvas_drag, .release = canvas_release, .motion = canvas_motion };

int main(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "usage: slynxsvg [FILE.svg]\n");
        return 2;
    }
    if (argc == 2) {
        snprintf(FILE_NAME, sizeof FILE_NAME, "%s", argv[1]);
        if (!load(FILE_NAME)) {
            fprintf(stderr, "slynxsvg: can't read %s\n", FILE_NAME);
            return 1;
        }
    }
    A = sx_open();
    if (!A) {
        fprintf(stderr, "slynxsvg: no X display\n");
        return 1;
    }
    char title[1100];
    const char *base = strrchr(FILE_NAME, '/');
    snprintf(title, sizeof title, "%s%sslynxsvg", TEXT ? (base ? base + 1 : FILE_NAME) : "", TEXT ? " - " : "");
    W = sx_window_new(A, title, sx_px(A, 900), sx_px(A, 760), sx_px(A, 300), sx_px(A, 260), NULL, layout, NULL);
    CANVAS = calloc(1, sizeof *CANVAS);
    CANVAS->cls = &CANVAS_CLASS;
    CANVAS->visible = 1;
    sx_window_add(W, CANVAS);
    SAY = sx_label_new(W, "", SX_LABEL_DIM);
    OPEN = sx_entry_new(W, "", "the SVG to open, e.g. ~/Desktop/slynx-logo/happy-eyes-v.svg");
    sx_widget_on_change(OPEN, open_file, NULL);
    sx_widget_show(OPEN, !TEXT);
    W->on_key = on_key;
    sx_window_take_drops(W, dropped, NULL);
    say(NULL);
    sx_window_relayout(W);
    if (!TEXT)
        sx_window_focus(W, OPEN);
    sx_main(A);
    return 0;
}
