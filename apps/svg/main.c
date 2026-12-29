/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsvg: a small editor for simple drawings (slynx's icons, a logo): shapes made of points,
 * straight lines and Bézier curves, filled, outlined or both. No text, no layers, nothing fancy.
 *
 *   slynxsvg [FILE.svg]     opens it (none: a new 32 × 32 drawing); or drop an SVG on the window
 *
 * On the canvas
 *   click a point            chosen (Shift: added to the chosen, or taken out)
 *   drag a point             it and every chosen one move together (on the grid: G)
 *   drag on empty space      a frame: the points in it are chosen (Shift: added)
 *   click empty space        a new point: after the chosen end of a path, else a new shape
 *   click on a line          a point put into it
 *   drag a curve's handle    the curve bends (the handles show at the chosen points)
 *
 * Keys
 *   Delete, Backspace        the chosen points go
 *   M                        the chosen points merge into one (two ends: the paths join, or close)
 *   B                        the line into the chosen point becomes a curve, or a line again
 *   C                        the chosen points' paths closed, or open again
 *   N                        the next click starts a new shape
 *   F, O                     the chosen shapes filled, outlined (both: both)
 *   G                        the grid: halves, whole units, free
 *   Ctrl+A all · Esc none · Ctrl+Z undo · Ctrl+Y, Ctrl+Shift+Z redo
 *   Ctrl+N new · Ctrl+O open · Ctrl+S save · Ctrl+Shift+S save as · Ctrl+Q close
 *
 * Read: <path> (M L H V C S Q T A Z, relative too), <rect> <circle> <ellipse> <line> <polyline>
 * <polygon>, with their transform and their groups' (and a group's fill or stroke); arcs and Q
 * curves become C curves. What else a file has (text, pictures, its colours …) goes when it's saved over: asked
 * first (lost_in). Written: one <path> per shape, absolute M L C Z, in the theme's
 * gradient (slynx's icons' colours), its fill and its outline as set here. */
#define _GNU_SOURCE
#include "slynx.h"
#include "svg/svg.h"
#include "svg/svgrast.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define UNDO 200

/* ---- the drawing ---------------------------------------------------------------------------- */
typedef struct {
    double x, y;
    int curve;                          /* the segment into this point (from the one before it; the
                                         * first's: from the last, in a closed path) is a curve */
    double c1x, c1y, c2x, c2y;          /* its handles: c1 at the one before, c2 at this one */
    int sel;
} Node;

typedef struct {
    Node *n;
    int nn, cap;
    int closed;
} Sub;

typedef struct {
    Sub *s;
    int ns, cap;
    int fill, stroke;
    double width;
} Shape;

static Shape *SH;
static int NSH, CAPSH;
static double VB[4] = { 0, 0, 32, 32 };
static int NEW_SHAPE = 1;               /* the next click on empty space starts a shape */

static Shape *shape_new(int fill, int stroke, double width)
{
    if (NSH == CAPSH)
        SH = realloc(SH, sizeof *SH * (size_t) (CAPSH = CAPSH ? CAPSH * 2 : 16));
    Shape *s = &SH[NSH++];
    memset(s, 0, sizeof *s);
    s->fill = fill, s->stroke = stroke, s->width = width;
    return s;
}

static Sub *sub_new(Shape *s)
{
    if (s->ns == s->cap)
        s->s = realloc(s->s, sizeof *s->s * (size_t) (s->cap = s->cap ? s->cap * 2 : 4));
    Sub *b = &s->s[s->ns++];
    memset(b, 0, sizeof *b);
    return b;
}

static Node *node_insert(Sub *b, int at, double x, double y)
{
    if (b->nn == b->cap)
        b->n = realloc(b->n, sizeof *b->n * (size_t) (b->cap = b->cap ? b->cap * 2 : 16));
    memmove(b->n + at + 1, b->n + at, sizeof *b->n * (size_t) (b->nn - at));
    b->nn++;
    Node *n = &b->n[at];
    memset(n, 0, sizeof *n);
    n->x = x, n->y = y;
    return n;
}

static void node_remove(Sub *b, int at)
{
    memmove(b->n + at, b->n + at + 1, sizeof *b->n * (size_t) (b->nn - at - 1));
    b->nn--;
}

static void drawing_free(void)
{
    for (int i = 0; i < NSH; i++) {
        for (int j = 0; j < SH[i].ns; j++)
            free(SH[i].s[j].n);
        free(SH[i].s);
    }
    NSH = 0;
}

/* empty paths and shapes go */
static void tidy(void)
{
    for (int i = 0; i < NSH; i++) {
        Shape *s = &SH[i];
        for (int j = 0; j < s->ns; j++)
            if (!s->s[j].nn) {
                free(s->s[j].n);
                memmove(s->s + j, s->s + j + 1, sizeof *s->s * (size_t) (s->ns - j - 1));
                s->ns--, j--;
            }
        if (!s->ns) {
            free(s->s);
            memmove(SH + i, SH + i + 1, sizeof *SH * (size_t) (NSH - i - 1));
            NSH--, i--;
        }
    }
}

/* ---- reading -------------------------------------------------------------------------------- */
typedef struct {
    double a, b, c, d, e, f;            /* x' = a x + c y + e, y' = b x + d y + f */
} Mat;

static const Mat ID = { 1, 0, 0, 1, 0, 0 };

static Mat mul(Mat m, Mat n)            /* n first, then m */
{
    return (Mat) { m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b, m.a * n.c + m.c * n.d, m.b * n.c + m.d * n.d,
                   m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f };
}

static void apply(const Mat *m, double *x, double *y)
{
    double nx = m->a * *x + m->c * *y + m->e, ny = m->b * *x + m->d * *y + m->f;
    *x = nx, *y = ny;
}

static const char *num(const char *s, const char *end, double *out)
{
    while (s < end && (isspace((unsigned char) *s) || *s == ','))
        s++;
    if (s >= end)
        return NULL;
    char *e;
    *out = strtod(s, &e);
    return e == s || e > end ? NULL : e;
}

/* transform="translate(1 2) scale(.1)": one matrix */
static Mat transform_of(const char *t)
{
    Mat m = ID;
    while (t && *t) {
        while (*t && !isalpha((unsigned char) *t))
            t++;
        if (!*t)
            break;
        const char *name = t, *open = strchr(t, '('), *close = open ? strchr(open, ')') : NULL;
        if (!open || !close)
            break;
        double v[6] = { 0 };
        int k = 0;
        for (const char *p = open + 1; k < 6 && (p = num(p, close, &v[k])); k++)
            ;
        Mat n = ID;
        if (!strncmp(name, "matrix", 6) && k == 6) {
            n = (Mat) { v[0], v[1], v[2], v[3], v[4], v[5] };
        } else if (!strncmp(name, "translate", 9)) {
            n.e = v[0], n.f = k > 1 ? v[1] : 0;
        } else if (!strncmp(name, "scale", 5)) {
            n.a = v[0], n.d = k > 1 ? v[1] : v[0];
        } else if (!strncmp(name, "rotate", 6)) {
            double r = v[0] * M_PI / 180, cs = cos(r), sn = sin(r);
            Mat rot = { cs, sn, -sn, cs, 0, 0 };
            if (k == 3) {
                Mat to = { 1, 0, 0, 1, v[1], v[2] }, back = { 1, 0, 0, 1, -v[1], -v[2] };
                n = mul(mul(to, rot), back);
            } else {
                n = rot;
            }
        } else if (!strncmp(name, "skewX", 5)) {
            n.c = tan(v[0] * M_PI / 180);
        } else if (!strncmp(name, "skewY", 5)) {
            n.b = tan(v[0] * M_PI / 180);
        }
        m = mul(m, n);
        t = close + 1;
    }
    return m;
}

/* an attribute's value in a tag, or from its style="name:value"; 1 found */
static int attr(const char *tag, const char *end, const char *name, char *out, size_t n)
{
    size_t nl = strlen(name);
    for (const char *p = tag; p && p < end; p++) {
        p = strstr(p, name);
        if (!p || p >= end)
            break;
        if ((p == tag || isspace((unsigned char) p[-1])) && p[nl] == '=' && (p[nl + 1] == '"' || p[nl + 1] == '\'')) {
            char q = p[nl + 1];
            const char *b = p + nl + 2, *e = strchr(b, q);
            if (!e || e > end)
                return 0;
            snprintf(out, n, "%.*s", (int) (e - b), b);
            return 1;
        }
    }
    char st[1024];
    if (strcmp(name, "style") && attr(tag, end, "style", st, sizeof st)) {
        char *p = strstr(st, name);
        while (p && p != st && p[-1] != ';' && !isspace((unsigned char) p[-1]))
            p = strstr(p + 1, name);
        if (p && p[nl] == ':') {
            p += nl + 1;
            while (isspace((unsigned char) *p))
                p++;
            snprintf(out, n, "%.*s", (int) strcspn(p, ";"), p);
            return 1;
        }
    }
    return 0;
}

/* how it's drawn, as the groups around say */
typedef struct {
    Mat m;
    int fill, stroke;                   /* -1 not said */
    double width;
} Style;

static Shape *CUR;                      /* the shape being read */
static Sub *CSUB;

static void read_start(double x, double y)
{
    CSUB = sub_new(CUR);
    node_insert(CSUB, 0, x, y);
}

static void read_line(double x, double y)
{
    if (!CSUB)
        read_start(x, y);
    else
        node_insert(CSUB, CSUB->nn, x, y);
}

static void read_curve(double x1, double y1, double x2, double y2, double x, double y)
{
    if (!CSUB)
        read_start(x1, y1);
    Node *n = node_insert(CSUB, CSUB->nn, x, y);
    n->curve = 1, n->c1x = x1, n->c1y = y1, n->c2x = x2, n->c2y = y2;
}

/* Z: closed; a last point on the first one is that point (its curve goes into the first) */
static void read_close(void)
{
    if (!CSUB || !CSUB->nn)
        return;
    Node *f = &CSUB->n[0], *l = &CSUB->n[CSUB->nn - 1];
    if (CSUB->nn > 1 && fabs(f->x - l->x) < 1e-9 && fabs(f->y - l->y) < 1e-9) {
        f->curve = l->curve, f->c1x = l->c1x, f->c1y = l->c1y, f->c2x = l->c2x, f->c2y = l->c2y;
        node_remove(CSUB, CSUB->nn - 1);
    }
    CSUB->closed = 1;
}

/* an arc as curves (SVG's endpoint form; each part at most a quarter turn) */
static void read_arc(double x0, double y0, double rx, double ry, double rot, int large, int sweep, double x, double y)
{
    if (fabs(x - x0) < 1e-12 && fabs(y - y0) < 1e-12)
        return;
    rx = fabs(rx), ry = fabs(ry);
    if (rx < 1e-12 || ry < 1e-12) {
        read_line(x, y);
        return;
    }
    double ph = rot * M_PI / 180, cp = cos(ph), sp = sin(ph);
    double dx = (x0 - x) / 2, dy = (y0 - y) / 2;
    double x1 = cp * dx + sp * dy, y1 = -sp * dx + cp * dy;
    double lam = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
    if (lam > 1)
        rx *= sqrt(lam), ry *= sqrt(lam);
    double num2 = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    double den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double co = (large == sweep ? -1 : 1) * sqrt(fmax(0, num2 / den));
    double cxp = co * rx * y1 / ry, cyp = -co * ry * x1 / rx;
    double cx = cp * cxp - sp * cyp + (x0 + x) / 2, cy = sp * cxp + cp * cyp + (y0 + y) / 2;
    double t1 = atan2((y1 - cyp) / ry, (x1 - cxp) / rx), t2 = atan2((-y1 - cyp) / ry, (-x1 - cxp) / rx);
    double dt = t2 - t1;
    if (sweep && dt < 0)
        dt += 2 * M_PI;
    else if (!sweep && dt > 0)
        dt -= 2 * M_PI;
    int parts = (int) ceil(fabs(dt) / (M_PI / 2));
    double step = dt / parts, k = 4.0 / 3 * tan(step / 4);
    for (int i = 0; i < parts; i++) {
        double a1 = t1 + i * step, a2 = a1 + step;
        double ex1 = cos(a1), ey1 = sin(a1), ex2 = cos(a2), ey2 = sin(a2);
        double pts[6] = { ex1 - k * ey1, ey1 + k * ex1, ex2 + k * ey2, ey2 - k * ex2, ex2, ey2 };
        for (int j = 0; j < 6; j += 2) {
            double ux = pts[j] * rx, uy = pts[j + 1] * ry;
            pts[j] = cp * ux - sp * uy + cx, pts[j + 1] = sp * ux + cp * uy + cy;
        }
        read_curve(pts[0], pts[1], pts[2], pts[3], i == parts - 1 ? x : pts[4], i == parts - 1 ? y : pts[5]);
    }
}

static void read_d(const char *s, const char *end)
{
    double cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;   /* lc: the last control point (S, T) */
    char op = 0, prev = 0;
    CSUB = NULL;
    while (s < end) {
        while (s < end && (isspace((unsigned char) *s) || *s == ','))
            s++;
        if (s >= end)
            break;
        if (isalpha((unsigned char) *s))
            op = *s++;
        else if (!op)
            return;
        int rel = islower((unsigned char) op);
        char u = (char) toupper((unsigned char) op);
        double v[7];
        const char *t = s;
        int n = u == 'Z' ? 0 : u == 'H' || u == 'V' ? 1 : u == 'M' || u == 'L' || u == 'T' ? 2 : u == 'S' || u == 'Q' ? 4
              : u == 'C' ? 6 : u == 'A' ? 7 : -1;
        if (n < 0)
            return;
        for (int i = 0; i < n; i++)
            if (!(t = num(t, end, &v[i])))
                return;
        s = t;
        char this_op = op;
        switch (u) {
        case 'Z':
            read_close();
            cx = sx, cy = sy;
            CSUB = NULL;
            op = 0;
            break;
        case 'M':
            if (rel) v[0] += cx, v[1] += cy;
            read_start(v[0], v[1]);
            cx = sx = v[0], cy = sy = v[1];
            op = rel ? 'l' : 'L';       /* more pairs after M are lines */
            break;
        case 'L': case 'H': case 'V':
            if (u == 'H') v[1] = cy, v[0] += rel ? cx : 0;
            else if (u == 'V') v[1] = v[0] + (rel ? cy : 0), v[0] = cx;
            else if (rel) v[0] += cx, v[1] += cy;
            read_line(v[0], v[1]);
            cx = v[0], cy = v[1];
            break;
        case 'C':
            if (rel)
                for (int i = 0; i < 6; i += 2) v[i] += cx, v[i + 1] += cy;
            read_curve(v[0], v[1], v[2], v[3], v[4], v[5]);
            lcx = v[2], lcy = v[3], cx = v[4], cy = v[5];
            break;
        case 'S': {
            if (rel)
                for (int i = 0; i < 4; i += 2) v[i] += cx, v[i + 1] += cy;
            int smooth = prev && strchr("CcSs", prev) != NULL;
            double x1 = smooth ? 2 * cx - lcx : cx, y1 = smooth ? 2 * cy - lcy : cy;
            read_curve(x1, y1, v[0], v[1], v[2], v[3]);
            lcx = v[0], lcy = v[1], cx = v[2], cy = v[3];
            break;
        }
        case 'Q': case 'T': {
            double qx, qy, x, y;
            if (u == 'Q') {
                if (rel)
                    for (int i = 0; i < 4; i += 2) v[i] += cx, v[i + 1] += cy;
                qx = v[0], qy = v[1], x = v[2], y = v[3];
            } else {
                if (rel) v[0] += cx, v[1] += cy;
                int smooth = prev && strchr("QqTt", prev) != NULL;
                qx = smooth ? 2 * cx - lcx : cx, qy = smooth ? 2 * cy - lcy : cy, x = v[0], y = v[1];
            }
            /* a quadratic curve is a cubic one with its handles two thirds of the way */
            read_curve(cx + 2.0 / 3 * (qx - cx), cy + 2.0 / 3 * (qy - cy), x + 2.0 / 3 * (qx - x), y + 2.0 / 3 * (qy - y), x, y);
            lcx = qx, lcy = qy, cx = x, cy = y;
            break;
        }
        case 'A':
            if (rel) v[5] += cx, v[6] += cy;
            read_arc(cx, cy, v[0], v[1], v[2], v[3] != 0, v[4] != 0, v[5], v[6]);
            cx = v[5], cy = v[6];
            break;
        }
        prev = this_op;
    }
}

/* every point of a shape through m */
static void transform_shape(Shape *s, const Mat *m)
{
    for (int j = 0; j < s->ns; j++)
        for (int k = 0; k < s->s[j].nn; k++) {
            Node *n = &s->s[j].n[k];
            apply(m, &n->x, &n->y);
            apply(m, &n->c1x, &n->c1y);
            apply(m, &n->c2x, &n->c2y);
        }
    s->width *= sqrt(fabs(m->a * m->d - m->b * m->c));
}

static int on_value(const char *v)      /* fill="…": 0 none, 1 something */
{
    return strcasecmp(v, "none") != 0 && strcasecmp(v, "transparent") != 0;
}

/* one element: its shape, drawn as it and its groups say */
static void read_element(const char *name, const char *tag, const char *end, Style *st)
{
    char v[4096];
    Style me = *st;
    if (attr(tag, end, "fill", v, sizeof v))
        me.fill = on_value(v);
    if (attr(tag, end, "stroke", v, sizeof v))
        me.stroke = on_value(v);
    if (attr(tag, end, "stroke-width", v, sizeof v))
        me.width = atof(v);
    if (attr(tag, end, "transform", v, sizeof v))
        me.m = mul(me.m, transform_of(v));
    if (!strcmp(name, "g") || !strcmp(name, "svg")) {
        *st = me;                       /* for what's inside */
        return;
    }
    /* SVG's own defaults: filled, no outline */
    CUR = shape_new(me.fill < 0 ? 1 : me.fill, me.stroke < 0 ? 0 : me.stroke, me.width > 0 ? me.width : 1);
    CSUB = NULL;
    double a[6] = { 0 };
    const char *nm[6];
    if (!strcmp(name, "path")) {
        size_t cap = (size_t) (end - tag) + 1;
        char *d = malloc(cap);
        if (d && attr(tag, end, "d", d, cap))
            read_d(d, d + strlen(d));
        free(d);
    } else if (!strcmp(name, "rect")) {
        nm[0] = "x", nm[1] = "y", nm[2] = "width", nm[3] = "height";
        for (int i = 0; i < 4; i++)
            if (attr(tag, end, nm[i], v, sizeof v))
                a[i] = atof(v);
        read_start(a[0], a[1]), read_line(a[0] + a[2], a[1]), read_line(a[0] + a[2], a[1] + a[3]);
        read_line(a[0], a[1] + a[3]), read_close();
    } else if (!strcmp(name, "circle") || !strcmp(name, "ellipse")) {
        nm[0] = "cx", nm[1] = "cy", nm[2] = name[0] == 'c' ? "r" : "rx", nm[3] = name[0] == 'c' ? "r" : "ry";
        for (int i = 0; i < 4; i++)
            if (attr(tag, end, nm[i], v, sizeof v))
                a[i] = atof(v);
        read_start(a[0] + a[2], a[1]);
        read_arc(a[0] + a[2], a[1], a[2], a[3], 0, 0, 1, a[0] - a[2], a[1]);
        read_arc(a[0] - a[2], a[1], a[2], a[3], 0, 0, 1, a[0] + a[2], a[1]);
        read_close();
    } else if (!strcmp(name, "line")) {
        nm[0] = "x1", nm[1] = "y1", nm[2] = "x2", nm[3] = "y2";
        for (int i = 0; i < 4; i++)
            if (attr(tag, end, nm[i], v, sizeof v))
                a[i] = atof(v);
        read_start(a[0], a[1]), read_line(a[2], a[3]);
        if (me.stroke < 0)
            CUR->stroke = 1, CUR->fill = 0;
    } else if (!strcmp(name, "polyline") || !strcmp(name, "polygon")) {
        size_t cap = (size_t) (end - tag) + 1;      /* all of them, however many */
        char *all = malloc(cap);
        if (all && attr(tag, end, "points", all, cap)) {
            const char *p = all, *e = all + strlen(all);
            double x, y;
            int first = 1;
            while ((p = num(p, e, &x)) && (p = num(p, e, &y))) {
                if (first)
                    read_start(x, y), first = 0;
                else
                    read_line(x, y);
            }
            if (name[4] == 'g')
                read_close();
        }
        free(all);
    }
    transform_shape(CUR, &me.m);
    tidy();
}

/* the whole file: its viewBox, then every element with its groups' style */
static void parse_svg(const char *text)
{
    drawing_free();
    VB[0] = VB[1] = 0, VB[2] = VB[3] = 32;
    Style stack[64];
    int depth = 0, seen_svg = 0;
    stack[0] = (Style) { ID, -1, -1, -1 };
    for (const char *p = text; (p = strchr(p, '<'));) {
        if (!strncmp(p, "<!--", 4)) {
            const char *e = strstr(p, "-->");
            p = e ? e + 3 : p + 4;
            continue;
        }
        if (p[1] == '?' || p[1] == '!') {
            p++;
            continue;
        }
        const char *end = strchr(p, '>');
        if (!end)
            break;
        if (p[1] == '/') {              /* a closing tag: back to the group around it */
            const char *q = p + (strncmp(p + 2, "svg:", 4) ? 2 : 6);
            if (depth > 0 && (!strncmp(q, "g>", 2) || !strncmp(q, "g ", 2) || !strncmp(q, "svg", 3)))
                depth--;
            p = end + 1;
            continue;
        }
        char name[32];
        int k = 0;
        for (const char *q = p + 1; k < 31 && (isalnum((unsigned char) *q) || *q == ':'); q++)
            name[k++] = *q;
        name[k] = 0;
        if (!strncmp(name, "svg:", 4))      /* with the namespace before it: the same */
            memmove(name, name + 4, strlen(name + 4) + 1);
        int self = end[-1] == '/';
        if (!strcmp(name, "svg") && !seen_svg) {
            char v[128];
            if (attr(p, end, "viewBox", v, sizeof v)) {
                sscanf(v, "%lf %lf %lf %lf", &VB[0], &VB[1], &VB[2], &VB[3]);
            } else if (attr(p, end, "width", v, sizeof v)) {
                VB[2] = atof(v);
                if (attr(p, end, "height", v, sizeof v))
                    VB[3] = atof(v);
            }
            if (VB[2] <= 0 || VB[3] <= 0)
                VB[2] = VB[3] = 32;
            seen_svg = 1;
        }
        if (!strcmp(name, "defs") || !strcmp(name, "clipPath") || !strcmp(name, "mask") || !strcmp(name, "text") ||
            !strcmp(name, "linearGradient") || !strcmp(name, "radialGradient") || !strcmp(name, "symbol") ||
            !strcmp(name, "metadata") || !strcmp(name, "title") || !strcmp(name, "style")) {
            if (!self) {                /* what's inside isn't drawn here (and no text at all) */
                char close[48];
                snprintf(close, sizeof close, "</%s", name);
                const char *e = strstr(end, close);
                p = e ? e : end + 1;
                continue;
            }
        } else if (!strcmp(name, "g") || !strcmp(name, "svg")) {
            if (!self && depth < 63) {
                stack[depth + 1] = stack[depth];
                depth++;
                read_element(name, p, end, &stack[depth]);
            }
        } else if (!strcmp(name, "path") || !strcmp(name, "rect") || !strcmp(name, "circle") ||
                   !strcmp(name, "ellipse") || !strcmp(name, "line") || !strcmp(name, "polyline") ||
                   !strcmp(name, "polygon")) {
            Style st = stack[depth];
            read_element(name, p, end, &st);
        }
        p = end + 1;
    }
    NEW_SHAPE = 1;
}

/* ---- what a file has that the drawing hasn't: gone when it's saved over ---- */
enum { L_TEXT = 1, L_PICTURES = 2, L_COPIES = 4, L_MASKS = 8, L_EFFECTS = 16, L_OTHER = 32, L_COLOURS = 64 };

static int lost_in(const char *text)
{
    static const struct { const char *name; int what; } KNOWN[] = {
        { "text", L_TEXT }, { "image", L_PICTURES }, { "use", L_COPIES }, { "mask", L_MASKS }, { "clipPath", L_MASKS },
        { "filter", L_EFFECTS }, { "pattern", L_EFFECTS }, { "marker", L_EFFECTS }, { "animate", L_OTHER },
        { "animateTransform", L_OTHER }, { "animateMotion", L_OTHER }, { "set", L_OTHER }, { "foreignObject", L_OTHER },
        { "script", L_OTHER }, { "switch", L_OTHER }, { "mesh", L_OTHER }, { "video", L_OTHER },
    };
    int lost = strstr(text, "class=\"slynx-1\"") ? 0 : L_COLOURS;     /* the theme's already (slynx's icons, ours) */
    for (const char *p = text; (p = strchr(p, '<')); p++) {
        if (!strncmp(p, "<!--", 4)) {
            const char *e = strstr(p, "-->");
            if (!e)
                break;
            p = e;
            continue;
        }
        p += !strncmp(p, "<svg:", 5) ? 4 : 0;       /* "<svg:text …" is the same */
        size_t n = strspn(p + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
        for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++)
            if (strlen(KNOWN[i].name) == n && !strncmp(p + 1, KNOWN[i].name, n) && p[1 + n] != ':')
                lost |= KNOWN[i].what;
    }
    return lost;
}

/* ---- writing -------------------------------------------------------------------------------- */
typedef struct {
    char *s;
    size_t len, cap;
} Buf;

static void put(Buf *b, const char *s)
{
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, s, n + 1);
    b->len += n;
}

static void fmt(char *o, size_t n, double v)
{
    snprintf(o, n, "%.2f", fabs(v) < 0.005 ? 0 : v);
    char *e = o + strlen(o) - 1;        /* 3.50 → 3.5, 4.00 → 4 */
    while (*e == '0')
        *e-- = 0;
    if (*e == '.')
        *e = 0;
}

static void put_xy(Buf *b, double x, double y)
{
    char sx[32], sy[32], t[80];
    fmt(sx, sizeof sx, x), fmt(sy, sizeof sy, y);
    snprintf(t, sizeof t, "%s %s", sx, sy);
    put(b, t);
}

static void put_segment(Buf *b, const Node *n)
{
    if (n->curve) {
        put(b, " C");
        put_xy(b, n->c1x, n->c1y), put(b, " "), put_xy(b, n->c2x, n->c2y), put(b, " ");
    } else {
        put(b, " L");
    }
    put_xy(b, n->x, n->y);
}

/* the drawing as an SVG: what's saved, and what's shown */
static char *svg_text(void)
{
    Buf b = { 0 };
    char w[32], h[32], x0[32], y0[32];
    fmt(x0, sizeof x0, VB[0]), fmt(y0, sizeof y0, VB[1]), fmt(w, sizeof w, VB[2]), fmt(h, sizeof h, VB[3]);
    char head[800];
    snprintf(head, sizeof head,
             "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%s %s %s %s\" width=\"%s\" height=\"%s\">\n"
             "  <!-- drawn in slynxsvg -->\n"
             "  <defs>\n"
             "    <linearGradient id=\"g\" gradientUnits=\"userSpaceOnUse\" x1=\"%s\" y1=\"%s\" x2=\"%g\" y2=\"%g\">\n"
             "      <stop offset=\"0\" class=\"slynx-1\" stop-color=\"currentColor\"/>\n"
             "      <stop offset=\"1\" class=\"slynx-2\" stop-color=\"currentColor\"/>\n"
             "    </linearGradient>\n"
             "  </defs>\n",
             x0, y0, w, h, w, h, x0, y0, VB[0] + VB[2], VB[1] + VB[3]);
    put(&b, head);
    for (int i = 0; i < NSH; i++) {
        const Shape *s = &SH[i];
        put(&b, "  <path d=\"");
        for (int j = 0; j < s->ns; j++) {
            const Sub *u = &s->s[j];
            if (!u->nn)
                continue;
            put(&b, j ? " M" : "M");
            put_xy(&b, u->n[0].x, u->n[0].y);
            for (int k = 1; k < u->nn; k++)
                put_segment(&b, &u->n[k]);
            if (u->closed) {
                if (u->n[0].curve)
                    put_segment(&b, &u->n[0]);
                put(&b, " Z");
            }
        }
        char sw[32], tail[300];
        fmt(sw, sizeof sw, s->width);
        snprintf(tail, sizeof tail,
                 "\" fill=\"%s\" stroke=\"%s\" stroke-width=\"%s\" stroke-linejoin=\"miter\" stroke-linecap=\"square\" "
                 "stroke-miterlimit=\"10\"/>\n",
                 s->fill ? "url(#g)" : "none", s->stroke ? "url(#g)" : "none", sw);
        put(&b, tail);
    }
    put(&b, "</svg>\n");
    return b.s;
}

/* ---- the window ----------------------------------------------------------------------------- */
static SxApp *A;
static SxWindow *W;
static SxWidget *CANVAS, *SAY, *FIELD, *B_NEW, *B_OPEN, *B_SAVE, *B_SAVEAS, *T_FILL, *T_LINE, *D_WIDTH;
static char FILE_NAME[1024];
static int FIELD_SAVE;                  /* the field asks where to save, not what to open */
static int SNAP = 1;                    /* 0 free, 1 halves, 2 whole units */
static int DIRTY;
static int LOST;                        /* what FILE_NAME has that a save over it drops (L_…), until that's answered */
enum { THEN_NOTHING, THEN_NEW, THEN_LOAD, THEN_QUIT };
static int THEN;                        /* what waits until the drawing is saved (or given up) */
static char THEN_PATH[1024];
static int ASKING;                      /* a question is open: one at a time */
static SxImage *PIC;
static int PIC_W, PIC_H;
static double K, OX, OY;                /* screen = O + (drawing - VB) * K */
static char *UNDO_STACK[UNDO], *REDO_STACK[UNDO];
static int NU, NR;
static const char *const WIDTHS[] = { "0.5", "1", "1.5", "2", "3", "4" };

static void say(const char *what);
static void refresh_picture(void);
static void tools_follow(void);

static void push(char **stack, int *n, char *s)
{
    if (*n == UNDO) {
        free(stack[0]);
        memmove(stack, stack + 1, sizeof *stack * (UNDO - 1));
        (*n)--;
    }
    stack[(*n)++] = s;
}

/* before a change: how it was, for Ctrl+Z */
static void remember(void)
{
    push(UNDO_STACK, &NU, svg_text());
    while (NR)
        free(REDO_STACK[--NR]);
}

static void changed(void)
{
    DIRTY = 1;
    refresh_picture();
    tools_follow();
    say(NULL);
    sx_widget_redraw(CANVAS);
}

static void step(char **from, int *nf, char **to, int *nt)
{
    if (!*nf)
        return;
    push(to, nt, svg_text());
    char *s = from[--*nf];
    parse_svg(s);
    free(s);
    NEW_SHAPE = 0;
    changed();
}

static int count_selected(void)
{
    int n = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++)
                n += SH[i].s[j].n[k].sel;
    return n;
}

static int count_points(void)
{
    int n = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            n += SH[i].s[j].nn;
    return n;
}

static void select_all(int on)
{
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++)
                SH[i].s[j].n[k].sel = on;
}

static int shape_selected(const Shape *s)
{
    for (int j = 0; j < s->ns; j++)
        for (int k = 0; k < s->s[j].nn; k++)
            if (s->s[j].n[k].sel)
                return 1;
    return 0;
}

static void say(const char *what)
{
    char s[1400];
    static const char *const SN[] = { N_("grid: free"), N_("grid: halves"), N_("grid: whole units") };
    const char *base = strrchr(FILE_NAME, '/');
    char points[200];
    /* TRANSLATORS: a drawing's points, how many of them are chosen */
    snprintf(points, sizeof points, _("%d points, %d chosen"), count_points(), count_selected());
    snprintf(s, sizeof s, "%s%s · %s · %s · %s", *FILE_NAME ? (base ? base + 1 : FILE_NAME) : _("new"),
             DIRTY ? _(" (changed)") : "", points, _(SN[SNAP]),
             what ? what
             : NEW_SHAPE ? _("click: a new shape · drag: choose points")
                         : _("click: a point · B curve · M merge · C close · N new shape · Del"));
    sx_label_set(SAY, s);
}

static void title(void)
{
    char t[1100];
    const char *base = strrchr(FILE_NAME, '/');
    snprintf(t, sizeof t, "%s - slynxsvg", *FILE_NAME ? (base ? base + 1 : FILE_NAME) : _("new"));
    sx_set_title(A, W->win, t);
}

/* ---- the picture: the drawing as it will be, in the theme's colours ------------------------ */
static void refresh_picture(void)
{
    if (PIC)
        sx_image_free(PIC);
    PIC = NULL;
    if (PIC_W <= 0 || PIC_H <= 0)
        return;
    char *o = svg_text();
    char h[3][8], css[512];
    sx_theme_harmony(h);
    snprintf(css, sizeof css, ".slynx-1{color:%s}.slynx-2{color:%s}.slynx-3{color:%s}", h[0], h[1], h[2]);
    nsvgSetUserCSS(css);
    NSVGimage *svg = nsvgParse(o, "px", 96.0f);
    nsvgSetUserCSS(NULL);
    free(o);
    if (!svg)
        return;
    unsigned char *rgba = calloc((size_t) PIC_W * (size_t) PIC_H, 4);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    if (rgba && r && svg->width > 0) {
        nsvgRasterize(r, svg, 0, 0, (float) (K * VB[2] / svg->width), rgba, PIC_W, PIC_H, PIC_W * 4);
        uint32_t *argb = malloc((size_t) PIC_W * (size_t) PIC_H * 4);
        for (size_t i = 0; argb && i < (size_t) PIC_W * (size_t) PIC_H; i++)
            argb[i] = (uint32_t) rgba[i * 4 + 3] << 24 | (uint32_t) rgba[i * 4] << 16 | (uint32_t) rgba[i * 4 + 1] << 8 |
                      rgba[i * 4 + 2];
        PIC = sx_image_new(A, argb, PIC_W, PIC_H);
        free(argb);
    }
    nsvgDeleteRasterizer(r);
    free(rgba);
    nsvgDelete(svg);
}

static void fit(SxWidget *w)
{
    double pad = sx_pt(A, 18);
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

static double scr_x(double x) { return OX + (x - VB[0]) * K; }
static double scr_y(double y) { return OY + (y - VB[1]) * K; }

/* the point before point k in its path (-1: none, the first of an open one) */
static int before(const Sub *u, int k)
{
    return k > 0 ? k - 1 : u->closed && u->nn > 1 ? u->nn - 1 : -1;
}

/* the handles show at chosen points: of the curves into and out of them */
static int handles_shown(const Sub *u, int k)
{
    const Node *n = &u->n[k];
    if (!n->curve)
        return 0;
    int b = before(u, k);
    return n->sel || (b >= 0 && u->n[b].sel);
}

static void bezier(const Node *p, const Node *n, double t, double *x, double *y)
{
    double m = 1 - t;
    *x = m * m * m * p->x + 3 * m * m * t * n->c1x + 3 * m * t * t * n->c2x + t * t * t * n->x;
    *y = m * m * m * p->y + 3 * m * m * t * n->c1y + 3 * m * t * t * n->c2y + t * t * t * n->y;
}

/* ---- the drag ------------------------------------------------------------------------------- */
static struct {
    int mode;                           /* 0 none, 1 points, 2 a handle, 3 a frame, 4 a click on empty space */
    int si, ui, ki, which;              /* the handle: its shape, path, point, 1 or 2 */
    double fx, fy;                      /* where it began (drawing) */
    double x0, y0, x1, y1;              /* the frame (screen) */
    double lx, ly;                      /* the grabbed point's place before the drag (drawing) */
    double done_x, done_y;              /* how far the chosen points have moved so far */
    int moved, shift;
} G;

static double snap(double v)
{
    double g = SNAP == 2 ? 1 : SNAP == 1 ? 0.5 : 0;
    return g ? round(v / g) * g : v;
}

static void canvas_paint(SxWidget *w, SxCanvas *c)
{
    SxTheme *t = &A->theme;
    sx_fill(c, &t->bg, w->x, w->y, w->w, w->h);
    fit(w);
    /* the grid: every unit faint, every fourth a little stronger */
    if (K >= 6) {
        for (int i = 0; i <= (int) VB[2]; i++)
            sx_line(c, i % 4 ? &t->surface : &t->border, OX + i * K, OY, OX + i * K, OY + VB[3] * K, 1);
        for (int i = 0; i <= (int) VB[3]; i++)
            sx_line(c, i % 4 ? &t->surface : &t->border, OX, OY + i * K, OX + VB[2] * K, OY + i * K, 1);
    } else {
        sx_line(c, &t->border, OX, OY, OX + VB[2] * K, OY, 1);
        sx_line(c, &t->border, OX, OY + VB[3] * K, OX + VB[2] * K, OY + VB[3] * K, 1);
    }
    if (PIC)
        sx_image_draw(c, PIC, (int) OX, (int) OY, PIC_W, PIC_H);
    /* the paths as thin lines (a shape with neither fill nor outline is still seen), the handles */
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++) {
                int b = before(u, k);
                if (b < 0)
                    continue;
                Node *n = &u->n[k], *p = &u->n[b];
                if (!n->curve) {
                    sx_line(c, &t->dim, scr_x(p->x), scr_y(p->y), scr_x(n->x), scr_y(n->y), 1);
                    continue;
                }
                double px = p->x, py = p->y;
                for (int s = 1; s <= 16; s++) {
                    double x, y;
                    bezier(p, n, s / 16.0, &x, &y);
                    sx_line(c, &t->dim, scr_x(px), scr_y(py), scr_x(x), scr_y(y), 1);
                    px = x, py = y;
                }
                if (handles_shown(u, k)) {
                    double r = sx_pt(A, 3);
                    sx_line(c, &t->accent, scr_x(p->x), scr_y(p->y), scr_x(n->c1x), scr_y(n->c1y), 1);
                    sx_line(c, &t->accent, scr_x(n->x), scr_y(n->y), scr_x(n->c2x), scr_y(n->c2y), 1);
                    sx_circle(c, &t->accent, scr_x(n->c1x), scr_y(n->c1y), r);
                    sx_circle(c, &t->accent, scr_x(n->c2x), scr_y(n->c2y), r);
                }
            }
        }
    int s = sx_pt(A, 5.25);
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++) {
                Node *n = &SH[i].s[j].n[k];
                int x = (int) scr_x(n->x), y = (int) scr_y(n->y);
                sx_fill(c, &t->bg, x - s / 2 - 1, y - s / 2 - 1, s + 2, s + 2);
                sx_fill(c, n->sel ? &t->accent : &t->fg, x - s / 2, y - s / 2, s, s);
            }
    if (G.mode == 3) {                  /* the frame */
        double x0 = fmin(G.x0, G.x1), y0 = fmin(G.y0, G.y1), x1 = fmax(G.x0, G.x1), y1 = fmax(G.y0, G.y1);
        sx_line(c, &t->accent, x0, y0, x1, y0, 1), sx_line(c, &t->accent, x1, y0, x1, y1, 1);
        sx_line(c, &t->accent, x1, y1, x0, y1, 1), sx_line(c, &t->accent, x0, y1, x0, y0, 1);
    }
}

/* the point at x, y (screen): 1 found */
static int point_at(double x, double y, int *si, int *ui, int *ki)
{
    double best = sx_pt(A, 6.75);
    int found = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++) {
                Node *n = &SH[i].s[j].n[k];
                double d = hypot(scr_x(n->x) - x, scr_y(n->y) - y);
                if (d <= best)
                    best = d, *si = i, *ui = j, *ki = k, found = 1;
            }
    return found;
}

static int handle_at(double x, double y, int *si, int *ui, int *ki, int *which)
{
    double best = sx_pt(A, 6);
    int found = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++) {
                if (!handles_shown(&SH[i].s[j], k))
                    continue;
                Node *n = &SH[i].s[j].n[k];
                double d1 = hypot(scr_x(n->c1x) - x, scr_y(n->c1y) - y), d2 = hypot(scr_x(n->c2x) - x, scr_y(n->c2y) - y);
                if (d1 <= best)
                    best = d1, *si = i, *ui = j, *ki = k, *which = 1, found = 1;
                if (d2 <= best)
                    best = d2, *si = i, *ui = j, *ki = k, *which = 2, found = 1;
            }
    return found;
}

/* the line (or curve) at x, y (screen): its path, the point it goes into, how far along it */
static int line_at(double x, double y, int *si, int *ui, int *ki, double *tt)
{
    double best = sx_pt(A, 4.5);
    int found = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++) {
                int b = before(u, k);
                if (b < 0)
                    continue;
                Node *n = &u->n[k], *p = &u->n[b];
                for (int s = 1; s < 40; s++) {
                    double t = s / 40.0, px, py;
                    if (n->curve)
                        bezier(p, n, t, &px, &py);
                    else
                        px = p->x + (n->x - p->x) * t, py = p->y + (n->y - p->y) * t;
                    double d = hypot(scr_x(px) - x, scr_y(py) - y);
                    if (d <= best)
                        best = d, *si = i, *ui = j, *ki = k, *tt = t, found = 1;
                }
            }
        }
    return found;
}

/* a point put into the line into point k, t along it (a curve split where it is: the same shape) */
static void split(Sub *u, int k, double t)
{
    int b = before(u, k);
    Node p = u->n[b], n = u->n[k];
    if (!n.curve) {
        node_insert(u, k, p.x + (n.x - p.x) * t, p.y + (n.y - p.y) * t);
    } else {
        double ax = p.x + (n.c1x - p.x) * t, ay = p.y + (n.c1y - p.y) * t;
        double bx = n.c1x + (n.c2x - n.c1x) * t, by = n.c1y + (n.c2y - n.c1y) * t;
        double cx = n.c2x + (n.x - n.c2x) * t, cy = n.c2y + (n.y - n.c2y) * t;
        double dx = ax + (bx - ax) * t, dy = ay + (by - ay) * t;
        double ex = bx + (cx - bx) * t, ey = by + (cy - by) * t;
        double fx = dx + (ex - dx) * t, fy = dy + (ey - dy) * t;
        Node *m = node_insert(u, k, fx, fy);
        m->curve = 1, m->c1x = ax, m->c1y = ay, m->c2x = dx, m->c2y = dy;
        Node *after = &u->n[k + 1];
        after->c1x = ex, after->c1y = ey, after->c2x = cx, after->c2y = cy;
    }
    select_all(0);
    u->n[k].sel = 1;
}

/* the one chosen point, when there is exactly one: 1 */
static int the_chosen(int *si, int *ui, int *ki)
{
    int n = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++)
                if (SH[i].s[j].n[k].sel)
                    *si = i, *ui = j, *ki = k, n++;
    return n == 1;
}

/* a click on empty space: a point after the chosen end of an open path (before its first);
 * else a new shape, drawn as the one before it (the first: outlined, as slynx's icons are) */
static void add_point(double x, double y)
{
    int si = 0, ui = 0, ki = 0;
    x = snap(x), y = snap(y);
    if (!NEW_SHAPE && the_chosen(&si, &ui, &ki) && !SH[si].s[ui].closed &&
        (ki == SH[si].s[ui].nn - 1 || ki == 0)) {
        Sub *u = &SH[si].s[ui];
        int at = ki == 0 && u->nn > 1 ? 0 : u->nn;
        select_all(0);
        node_insert(u, at, x, y)->sel = 1;
        return;
    }
    int fill = 0, stroke = 1;
    double width = 1.5;
    if (NSH)
        fill = SH[NSH - 1].fill, stroke = SH[NSH - 1].stroke, width = SH[NSH - 1].width;
    Shape *s = shape_new(fill, stroke, width);
    Sub *u = sub_new(s);
    select_all(0);
    node_insert(u, 0, x, y)->sel = 1;
    NEW_SHAPE = 0;
}

static void canvas_press(SxWidget *w, int x, int y, int button)
{
    if (button != 1)
        return;
    double sx = w->x + x, sy = w->y + y;
    int si = 0, ui = 0, ki = 0, which = 0;
    double tt = 0;
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XQueryPointer(A->dpy, W->win, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    memset(&G, 0, sizeof G);
    G.shift = (mask & ShiftMask) != 0;
    G.fx = (sx - OX) / K + VB[0], G.fy = (sy - OY) / K + VB[1];
    if (handle_at(sx, sy, &si, &ui, &ki, &which)) {
        remember();
        G.mode = 2, G.si = si, G.ui = ui, G.ki = ki, G.which = which;
        return;
    }
    if (point_at(sx, sy, &si, &ui, &ki)) {
        Node *n = &SH[si].s[ui].n[ki];
        if (G.shift) {
            n->sel = !n->sel;
        } else {
            if (!n->sel)
                select_all(0);
            n->sel = 1;
            remember();
            G.mode = 1, G.lx = n->x, G.ly = n->y;
        }
        NEW_SHAPE = 0;
        tools_follow();
        say(NULL);
        sx_widget_redraw(w);
        return;
    }
    if (line_at(sx, sy, &si, &ui, &ki, &tt)) {
        remember();
        split(&SH[si].s[ui], ki, tt);
        NEW_SHAPE = 0;
        Node *n = &SH[si].s[ui].n[ki];
        G.mode = 1, G.lx = n->x, G.ly = n->y, G.moved = 1;     /* the new point: a change already */
        changed();
        return;
    }
    /* empty space: a click adds, a drag draws a frame (decided when it moves or is let go) */
    G.mode = 4, G.x0 = G.x1 = sx, G.y0 = G.y1 = sy;
}

static void canvas_drag(SxWidget *w, int x, int y)
{
    double sx = w->x + x, sy = w->y + y;
    double dx = (sx - OX) / K + VB[0], dy = (sy - OY) / K + VB[1];
    if (G.mode == 4 && hypot(sx - G.x0, sy - G.y0) > sx_pt(A, 3))
        G.mode = 3;
    if (G.mode == 3) {
        G.x1 = sx, G.y1 = sy;
        sx_widget_redraw(w);
        return;
    }
    if (G.mode == 2) {
        Node *n = &SH[G.si].s[G.ui].n[G.ki];
        if (G.which == 1)
            n->c1x = snap(dx), n->c1y = snap(dy);
        else
            n->c2x = snap(dx), n->c2y = snap(dy);
        G.moved = 1;
        changed();
        return;
    }
    if (G.mode != 1)
        return;
    /* the grabbed point lands on the grid; every chosen one moves as far, and the handles at them */
    double ox = snap(G.lx + dx - G.fx) - G.lx, oy = snap(G.ly + dy - G.fy) - G.ly;
    double mx = ox - G.done_x, my = oy - G.done_y;
    if (fabs(mx) < 1e-12 && fabs(my) < 1e-12)
        return;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++) {
                Node *n = &u->n[k];
                if (n->sel) {
                    n->x += mx, n->y += my;
                    if (n->curve)
                        n->c2x += mx, n->c2y += my;
                }
                int b = before(u, k);
                if (n->curve && b >= 0 && u->n[b].sel)
                    n->c1x += mx, n->c1y += my;
            }
        }
    G.done_x = ox, G.done_y = oy;
    G.moved = 1;
    changed();
}

static void canvas_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    if (G.mode == 3) {                  /* the frame: the points in it */
        double x0 = fmin(G.x0, G.x1), y0 = fmin(G.y0, G.y1), x1 = fmax(G.x0, G.x1), y1 = fmax(G.y0, G.y1);
        if (!G.shift)
            select_all(0);
        for (int i = 0; i < NSH; i++)
            for (int j = 0; j < SH[i].ns; j++)
                for (int k = 0; k < SH[i].s[j].nn; k++) {
                    Node *n = &SH[i].s[j].n[k];
                    double px = scr_x(n->x), py = scr_y(n->y);
                    if (px >= x0 && px <= x1 && py >= y0 && py <= y1)
                        n->sel = 1;
                }
        NEW_SHAPE = 0;
        tools_follow();
    } else if (G.mode == 4) {           /* a click on empty space: a point */
        remember();
        add_point(G.fx, G.fy);
        changed();
    } else if ((G.mode == 1 || G.mode == 2) && !G.moved && NU) {
        free(UNDO_STACK[--NU]);         /* clicked without moving: nothing to undo */
    }
    G.mode = 0;
    say(NULL);
    sx_widget_redraw(w);
}

/* ---- the keys' work ------------------------------------------------------------------------- */
static void delete_chosen(void)
{
    if (!count_selected())
        return;
    remember();
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++)
                if (u->n[k].sel)
                    node_remove(u, k--);
            if (u->nn < 2)
                u->closed = 0;
            if (u->nn && !u->closed)
                u->n[0].curve = 0;
        }
    tidy();
    changed();
}

/* the order turned round: a curve from a to b (c1 near a, c2 near b) becomes the curve from b to
 * a with its handles swapped */
static void reverse(Sub *u)
{
    Node *r = malloc(sizeof *r * (size_t) u->nn);
    if (!r)
        return;
    for (int k = 0; k < u->nn; k++) {
        r[k] = u->n[u->nn - 1 - k];
        r[k].curve = 0;
    }
    for (int k = 1; k < u->nn; k++) {
        const Node *b = &u->n[k];       /* the segment u[k-1] → u[k] */
        if (!b->curve)
            continue;
        Node *into = &r[u->nn - k];     /* turned: u[k] → u[k-1], that is r[nn-1-k] → r[nn-k] */
        into->curve = 1;
        into->c1x = b->c2x, into->c1y = b->c2y, into->c2x = b->c1x, into->c2y = b->c1y;
    }
    memcpy(u->n, r, sizeof *r * (size_t) u->nn);
    free(r);
}

/* M: two ends of one path: it closes; ends of two paths: they join (the second follows the first);
 * else every chosen point goes to their middle, and the ones that then sit on each other are one */
static void merge_chosen(void)
{
    int sel[2][3], n = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++)
                if (SH[i].s[j].n[k].sel) {
                    if (n < 2)
                        sel[n][0] = i, sel[n][1] = j, sel[n][2] = k;
                    n++;
                }
    if (n < 2) {
        say(_("M: choose two or more points"));
        return;
    }
    remember();
    if (n == 2) {
        Sub *a = &SH[sel[0][0]].s[sel[0][1]], *b = &SH[sel[1][0]].s[sel[1][1]];
        int ka = sel[0][2], kb = sel[1][2];
        int a_end = !a->closed && (ka == 0 || ka == a->nn - 1), b_end = !b->closed && (kb == 0 || kb == b->nn - 1);
        if (a == b && a_end && b_end && a->nn > 2 && ka != kb) {
            Node *f = &a->n[0], *l = &a->n[a->nn - 1];
            double mx = (f->x + l->x) / 2, my = (f->y + l->y) / 2;
            f->curve = l->curve, f->c1x = l->c1x, f->c1y = l->c1y;
            f->c2x = l->c2x + mx - l->x, f->c2y = l->c2y + my - l->y;
            f->x = mx, f->y = my;
            node_remove(a, a->nn - 1);
            a->closed = 1;
            changed();
            return;
        }
        if (a != b && a_end && b_end) {
            if (ka == 0 && a->nn > 1)
                reverse(a);
            if (kb != 0 && b->nn > 1)
                reverse(b);
            Node *l = &a->n[a->nn - 1];
            Node f = b->n[0];
            double mx = (l->x + f.x) / 2, my = (l->y + f.y) / 2;
            if (l->curve)
                l->c2x += mx - l->x, l->c2y += my - l->y;
            l->x = mx, l->y = my;
            for (int k = 1; k < b->nn; k++) {
                Node keep = b->n[k];
                if (k == 1 && keep.curve)
                    keep.c1x += mx - f.x, keep.c1y += my - f.y;
                *node_insert(a, a->nn, keep.x, keep.y) = keep;
            }
            b->nn = 0;                  /* tidy takes it (and its shape, when that was all) */
            tidy();
            changed();
            return;
        }
    }
    double mx = 0, my = 0;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++)
            for (int k = 0; k < SH[i].s[j].nn; k++)
                if (SH[i].s[j].n[k].sel)
                    mx += SH[i].s[j].n[k].x, my += SH[i].s[j].n[k].y;
    mx /= n, my /= n;
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++)
                if (u->n[k].sel)
                    u->n[k].x = mx, u->n[k].y = my;
            for (int k = 1; k < u->nn; k++)
                if (fabs(u->n[k].x - u->n[k - 1].x) < 1e-9 && fabs(u->n[k].y - u->n[k - 1].y) < 1e-9) {
                    Node keep = u->n[k];        /* one point: the earlier one's way in, the later one's way out */
                    keep.curve = u->n[k - 1].curve, keep.c1x = u->n[k - 1].c1x, keep.c1y = u->n[k - 1].c1y;
                    keep.c2x = u->n[k - 1].c2x, keep.c2y = u->n[k - 1].c2y;
                    u->n[k - 1] = keep;
                    node_remove(u, k--);
                }
            if (u->closed && u->nn > 1 && fabs(u->n[0].x - u->n[u->nn - 1].x) < 1e-9 &&
                fabs(u->n[0].y - u->n[u->nn - 1].y) < 1e-9)
                node_remove(u, u->nn - 1);
        }
    tidy();
    changed();
}

/* B: the line into each chosen point a curve (its handles a third of the way), a curve a line
 * again; at the first point of an open path: the line out of it */
static void curve_chosen(void)
{
    if (!count_selected())
        return;
    remember();
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            for (int k = 0; k < u->nn; k++) {
                if (!u->n[k].sel)
                    continue;
                int at = k, b = before(u, k);
                if (b < 0) {
                    if (u->nn < 2)
                        continue;
                    at = 1, b = 0;
                }
                Node *n = &u->n[at], *p = &u->n[b];
                n->curve = !n->curve;
                if (n->curve) {
                    n->c1x = p->x + (n->x - p->x) / 3, n->c1y = p->y + (n->y - p->y) / 3;
                    n->c2x = p->x + (n->x - p->x) * 2 / 3, n->c2y = p->y + (n->y - p->y) * 2 / 3;
                }
            }
        }
    changed();
}

static void close_chosen(void)
{
    if (!count_selected())
        return;
    remember();
    for (int i = 0; i < NSH; i++)
        for (int j = 0; j < SH[i].ns; j++) {
            Sub *u = &SH[i].s[j];
            int any = 0;
            for (int k = 0; k < u->nn; k++)
                any |= u->n[k].sel;
            if (any && u->nn > 1) {
                u->closed = !u->closed;
                if (!u->closed)
                    u->n[0].curve = 0;
            }
        }
    changed();
}

/* fill, outline, width: of the chosen shapes (none chosen: the last one) */
static void style_chosen(int fill, int stroke, double width)
{
    if (!NSH)
        return;
    remember();
    int any = 0;
    for (int i = 0; i < NSH; i++)
        any |= shape_selected(&SH[i]);
    for (int i = 0; i < NSH; i++)
        if (any ? shape_selected(&SH[i]) : i == NSH - 1) {
            if (fill >= 0)
                SH[i].fill = fill;
            if (stroke >= 0)
                SH[i].stroke = stroke;
            if (width > 0)
                SH[i].width = width;
        }
    changed();
}

/* the switches show the chosen shape's (or the last one's) */
static void tools_follow(void)
{
    if (!T_FILL || !NSH)
        return;
    int pick = NSH - 1;
    for (int i = 0; i < NSH; i++)
        if (shape_selected(&SH[i]))
            pick = i;
    sx_check_set(T_FILL, SH[pick].fill);
    sx_check_set(T_LINE, SH[pick].stroke);
    int wi = 2;
    for (int i = 0; i < (int) (sizeof WIDTHS / sizeof WIDTHS[0]); i++)
        if (fabs(atof(WIDTHS[i]) - SH[pick].width) < 1e-6)
            wi = i;
    sx_dropdown_set(D_WIDTH, wi);
}

/* ---- files ---------------------------------------------------------------------------------- */
static void new_drawing(void)
{
    drawing_free();
    VB[0] = VB[1] = 0, VB[2] = VB[3] = 32;
    FILE_NAME[0] = 0;
    while (NU)
        free(UNDO_STACK[--NU]);
    while (NR)
        free(REDO_STACK[--NR]);
    NEW_SHAPE = 1;
    DIRTY = LOST = 0;
    PIC_W = 0;
    title();
    say(NULL);
    sx_widget_redraw(CANVAS);
}

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 && n < (64L << 20) ? calloc(1, (size_t) n + 1) : NULL;
    if (t && fread(t, 1, (size_t) n, f) != (size_t) n) {
        free(t);
        t = NULL;
    }
    fclose(f);
    return t;
}

static void expand(const char *given, char *out, size_t n)
{
    if (given[0] == '~' && getenv("HOME"))
        snprintf(out, n, "%s%s", getenv("HOME"), given + 1);
    else
        snprintf(out, n, "%s", given);
}

static int open_file(const char *given)
{
    char path[1024];
    expand(given, path, sizeof path);
    char *t = read_file(path);
    if (!t) {
        say(_("can't read that file"));
        return 0;
    }
    if (!strstr(t, "<svg")) {           /* a picture, something packed (.svgz): saved over, it would be gone */
        free(t);
        say(_("that isn't an SVG"));
        return 0;
    }
    new_drawing();
    parse_svg(t);
    LOST = lost_in(t);
    free(t);
    snprintf(FILE_NAME, sizeof FILE_NAME, "%s", path);
    DIRTY = 0;
    PIC_W = 0;                          /* fitted again: another size */
    title();
    tools_follow();
    say(NULL);
    sx_widget_redraw(CANVAS);
    return 1;
}

/* text into path: a new file beside it, then in its place, so there's always a whole one (a link stays a link).
 * Nothing may be made beside it: into it, as it is */
static int write_whole(const char *path, const char *text)
{
    char real[PATH_MAX], tmp[PATH_MAX + 16];
    if (!realpath(path, real))
        snprintf(real, sizeof real, "%s", path);
    struct stat st;
    int there = stat(real, &st) == 0;
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", real);
    int fd = mkstemp(tmp);
    if (fd < 0 && !there)
        return 0;
    if (fd >= 0) {
        mode_t mask = umask(0);
        umask(mask);
        if (fchmod(fd, there ? st.st_mode & 07777 : 0666 & ~mask) != 0) {
            /* the mode stays private: still whole */
        }
    }
    FILE *f = fd >= 0 ? fdopen(fd, "w") : fopen(real, "w");
    int ok = f && fputs(text, f) >= 0 && fflush(f) == 0 && (fd < 0 || fsync(fd) == 0);
    if (f && fclose(f) != 0)
        ok = 0;
    if (fd >= 0) {
        ok = ok && rename(tmp, real) == 0;
        if (!ok)
            unlink(tmp);
    }
    return ok;
}

static int open_file(const char *given);
static void field_ask(int saving);
static void field_close(void);

/* what waited for the save */
static void go_on(void)
{
    int what = THEN;
    THEN = THEN_NOTHING;
    if (what == THEN_NEW)
        new_drawing();
    else if (what == THEN_LOAD && open_file(THEN_PATH) && FIELD->visible)
        field_close();
    else if (what == THEN_QUIT)
        A->quit = 1;
}

static int save_to(const char *path)
{
    char *o = svg_text();
    int ok = write_whole(path, o);
    free(o);
    if (ok) {
        if (path != FILE_NAME)
            snprintf(FILE_NAME, sizeof FILE_NAME, "%s", path);
        DIRTY = LOST = 0;
        title();
        if (FIELD->visible && FIELD_SAVE)
            field_close();
    } else {
        THEN = THEN_NOTHING;            /* not saved: the drawing stays */
    }
    say(ok ? _("saved") : _("couldn't save there"));
    if (ok)
        go_on();
    return ok;
}

static void lost_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    ASKING = 0;
    if (button == 1)
        field_ask(1);
    else if (button == 2)
        save_to(FILE_NAME);
    else
        THEN = THEN_NOTHING;
}

/* over the file it came from: asked once when that has more than the drawing */
static void save_over(void)
{
    if (!LOST) {
        save_to(FILE_NAME);
        return;
    }
    if (ASKING)
        return;
    static const struct { int what; const char *name; } WHAT[] = {
        { L_TEXT, N_("text") }, { L_PICTURES, N_("pictures") }, { L_COPIES, N_("copies of shapes") }, { L_MASKS, N_("masks") },
        { L_EFFECTS, N_("effects and patterns") }, { L_OTHER, N_("animations or programs") },
    };
    char list[300] = "", text[900];
    for (size_t i = 0; i < sizeof WHAT / sizeof WHAT[0]; i++)
        if (LOST & WHAT[i].what)
            snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", *list ? ", " : "", _(WHAT[i].name));
    if (*list)
        /* TRANSLATORS: %s is a list: "text, pictures" */
        snprintf(text, sizeof text, LOST & L_COLOURS
                 ? _("This file has things slynxsvg can't draw: %s. Saving leaves them out, and its colours become the theme's.")
                 : _("This file has things slynxsvg can't draw: %s. Saving leaves them out."), list);
    else
        snprintf(text, sizeof text, "%s", _("Saving gives this file the theme's colours instead of its own."));
    const char *const B[] = { _("Cancel"), _("Save as…"), _("Save anyway") };
    ASKING = 1;
    static const SxAskOpts O = { .danger = 1 };     /* Enter alone overwrites nothing */
    sx_ask_full(A, W, _("Not everything would be kept"), text, B, 3, &O, lost_answer, NULL);
}

static char REPLACE[1024];

static void replace_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    ASKING = 0;
    if (button == 1)
        save_to(REPLACE);               /* else the field stays: another name */
}

/* a path typed for Save as */
static void save_as(const char *given)
{
    char path[1024];
    struct stat a, b;
    expand(given, path, sizeof path);
    if (!*path || ASKING)
        return;
    int there = stat(path, &a) == 0;
    if (there && S_ISDIR(a.st_mode)) {
        say(_("that's a folder: a name is missing"));
        return;
    }
    if (there && *FILE_NAME && stat(FILE_NAME, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
        save_over();                    /* the same file */
        return;
    }
    if (!there) {
        save_to(path);
        return;
    }
    snprintf(REPLACE, sizeof REPLACE, "%s", path);
    const char *base = strrchr(path, '/');
    char text[600];
    snprintf(text, sizeof text, _("\"%.200s\" is there already."), base ? base + 1 : path);
    const char *const B[] = { _("Cancel"), _("Replace") };
    ASKING = 1;
    static const SxAskOpts O = { .danger = 1 };
    sx_ask_full(A, W, _("Replace it?"), text, B, 2, &O, replace_answer, NULL);
}

static void save(void)
{
    if (*FILE_NAME)
        save_over();
    else
        field_ask(1);
}

static void unsaved_answer(int button, void *data)
{
    (void) data;
    ASKING = 0;
    if (button == 1) {
        go_on();                        /* the changes go with the drawing (new_drawing): a file that can't be opened
                                         * leaves both */
    } else if (button == 2) {
        save();                         /* it goes on once it's saved */
    } else {
        THEN = THEN_NOTHING;
    }
}

/* New, another file, the end: when the drawing has changes, asked first */
static void then(int what, const char *path)
{
    if (ASKING)
        return;
    THEN = what;
    if (path)
        expand(path, THEN_PATH, sizeof THEN_PATH);
    if (!DIRTY) {
        go_on();
        return;
    }
    const char *const B[] = { _("Cancel"), what == THEN_QUIT ? _("Close without saving") : _("Don't save"), _("Save") };
    ASKING = 1;
    sx_ask(A, W, _("Not saved"), _("The drawing has changes that aren't saved."), B, 3, unsaved_answer, NULL);
}

static void on_close(SxWindow *w, void *data)
{
    (void) w; (void) data;
    then(THEN_QUIT, NULL);
}

/* the field on top: where to save, or what to open */
static void field_ask(int saving)
{
    FIELD_SAVE = saving;
    sx_entry_set(FIELD, saving ? FILE_NAME : "");
    sx_entry_select(FIELD, 0, -1);      /* typing replaces it */
    sx_widget_show(FIELD, 1);
    sx_window_relayout(W);
    sx_window_focus(W, FIELD);
    say(saving ? _("where to save it (a path), Enter · Esc: not") : _("the SVG to open (a path), Enter · or drop one here"));
}

static void field_close(void)
{
    sx_widget_show(FIELD, 0);
    sx_window_relayout(W);
    sx_window_focus(W, NULL);
}

static void field_done(SxWidget *e, void *data)
{
    (void) data;
    const char *t = sx_entry_get(e);
    if (FIELD_SAVE)
        save_as(t);
    else if (*t)
        then(THEN_LOAD, t);
}

static void dropped(SxWindow *w, char **paths, int n, void *data)
{
    (void) w; (void) n; (void) data;
    then(THEN_LOAD, paths[0]);
}

/* ---- the buttons and switches --------------------------------------------------------------- */
static void on_button(SxWidget *b, void *data)
{
    (void) data;
    if (b == B_NEW)
        then(THEN_NEW, NULL);
    else if (b == B_OPEN)
        field_ask(0);
    else if (b == B_SAVE)
        save();
    else if (b == B_SAVEAS)
        field_ask(1);
}

static void on_style(SxWidget *w, void *data)
{
    (void) data;
    if (w == T_FILL)
        style_chosen(sx_check_get(w), -1, 0);
    else if (w == T_LINE)
        style_chosen(-1, sx_check_get(w), 0);
    else
        style_chosen(-1, -1, atof(WIDTHS[sx_dropdown_get(w)]));
}

/* F, O: every chosen shape filled (outlined) unless all of them are, then none */
static void toggle_style(int fill)
{
    int any = 0, all = 1;
    for (int i = 0; i < NSH; i++)
        if (shape_selected(&SH[i]))
            any = 1, all &= fill ? SH[i].fill : SH[i].stroke;
    if (!any)
        all = NSH ? (fill ? SH[NSH - 1].fill : SH[NSH - 1].stroke) : 0;
    if (fill)
        style_chosen(!all, -1, 0);
    else
        style_chosen(-1, !all, 0);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) data;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    if (FIELD->visible && w->focus == FIELD) {
        if (ks == XK_Escape) {
            THEN = THEN_NOTHING;
            field_close();
            say(NULL);
            return 1;
        }
        return 0;                       /* typing a path: the field's */
    }
    if (ctrl) {
        switch (ks) {
        case XK_s: case XK_S:
            if (shift) field_ask(1);
            else save();
            return 1;
        case XK_o: case XK_O: field_ask(0); return 1;
        case XK_n: case XK_N: then(THEN_NEW, NULL); return 1;
        case XK_a: case XK_A:
            select_all(1);
            NEW_SHAPE = 0;
            say(NULL);
            sx_widget_redraw(CANVAS);
            return 1;
        case XK_z: case XK_Z:
            if (shift) step(REDO_STACK, &NR, UNDO_STACK, &NU);
            else step(UNDO_STACK, &NU, REDO_STACK, &NR);
            return 1;
        case XK_y: case XK_Y: step(REDO_STACK, &NR, UNDO_STACK, &NU); return 1;
        case XK_q: case XK_Q: case XK_w: case XK_W: then(THEN_QUIT, NULL); return 1;
        }
        return 0;
    }
    switch (ks) {
    case XK_Delete: case XK_BackSpace: delete_chosen(); return 1;
    case XK_m: case XK_M: merge_chosen(); return 1;
    case XK_b: case XK_B: curve_chosen(); return 1;
    case XK_c: case XK_C: close_chosen(); return 1;
    case XK_n: case XK_N:
        select_all(0);
        NEW_SHAPE = 1;
        say(NULL);
        sx_widget_redraw(CANVAS);
        return 1;
    case XK_f: case XK_F: toggle_style(1); return 1;
    case XK_o: case XK_O: toggle_style(0); return 1;
    case XK_g: case XK_G: SNAP = (SNAP + 1) % 3; say(NULL); return 1;
    case XK_Escape:
        if (!count_selected() && sx_window_is_full(w)) {
            sx_window_full(w, 0);
            return 1;
        }
        select_all(0); say(NULL); sx_widget_redraw(CANVAS); return 1;
    }
    return 0;
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    if (!CANVAS || !SAY || !FIELD || !D_WIDTH)   /* sx_window_new lays out before the widgets exist */
        return;
    int pad = sx_pt(A, 7.5), ch = sx_control_height(A), lh = sx_font_height(A->font_small) + sx_pt(A, 7.5);
    int x = pad, y = pad, bw, bh;
    SxWidget *row[] = { B_NEW, B_OPEN, B_SAVE, B_SAVEAS, NULL, T_FILL, T_LINE, D_WIDTH };
    for (size_t i = 0; i < sizeof row / sizeof row[0]; i++) {
        if (!row[i]) {
            x += 2 * pad;
            continue;
        }
        sx_widget_size(row[i], &bw, &bh);
        sx_widget_place(row[i], x, y, bw, ch);
        x += bw + (row[i] == T_FILL ? 2 * pad : pad / 2);   /* the switches' names apart */
    }
    int top = y + ch + pad;
    if (FIELD->visible) {
        sx_widget_place(FIELD, pad, top, w->w - 2 * pad, ch);
        top += ch + pad;
    }
    sx_widget_place(CANVAS, 0, top, w->w, w->h - lh - top);
    sx_widget_place(SAY, pad, w->h - lh + sx_pt(A, 3), w->w - 2 * pad, lh - sx_pt(A, 4.5));
}

static const SxClass CANVAS_CLASS = { .name = "svg canvas", .paint = canvas_paint, .press = canvas_press,
                                      .drag = canvas_drag, .release = canvas_release };

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxsvg"))
        return 0;
    if (argc > 2) {
        fprintf(stderr, "usage: slynxsvg [FILE.svg]\n");
        return 2;
    }
    A = sx_open();
    if (!A) {
        fprintf(stderr, "slynxsvg: no X display\n");
        return 1;
    }
    W = sx_window_new(A, "slynxsvg", 720, 600, 390, 270, NULL, layout, NULL);
    B_NEW = sx_button_new(W, _("New"), SX_BUTTON_NORMAL);
    B_OPEN = sx_button_new(W, _("Open…"), SX_BUTTON_NORMAL);
    B_SAVE = sx_button_new(W, _("Save"), SX_BUTTON_ACCENT);
    B_SAVEAS = sx_button_new(W, _("Save as…"), SX_BUTTON_NORMAL);
    SxWidget *bs[] = { B_NEW, B_OPEN, B_SAVE, B_SAVEAS };
    for (int i = 0; i < 4; i++)
        sx_widget_on_change(bs[i], on_button, NULL);
    T_FILL = sx_toggle_new(W, _("Fill"), 0);
    T_LINE = sx_toggle_new(W, _("Outline"), 1);
    D_WIDTH = sx_dropdown_new(W, WIDTHS, (int) (sizeof WIDTHS / sizeof WIDTHS[0]), 2);
    sx_widget_tip(D_WIDTH, _("the outline's width"));
    sx_widget_on_change(T_FILL, on_style, NULL);
    sx_widget_on_change(T_LINE, on_style, NULL);
    sx_widget_on_change(D_WIDTH, on_style, NULL);
    CANVAS = calloc(1, sizeof *CANVAS);
    CANVAS->cls = &CANVAS_CLASS;
    CANVAS->visible = 1;
    sx_window_add(W, CANVAS);
    SAY = sx_label_new(W, "", SX_LABEL_DIM);
    FIELD = sx_entry_new(W, "", _("a path, e.g. ~/Desktop/cat.svg"));
    sx_widget_on_change(FIELD, field_done, NULL);
    sx_entry_paths(FIELD, 0);
    sx_widget_show(FIELD, 0);
    W->on_key = on_key;
    W->on_close = on_close;
    sx_window_take_drops(W, dropped, NULL);
    int bad = argc == 2 && !open_file(argv[1]);
    if (bad && access(argv[1], F_OK) != 0) {
        snprintf(FILE_NAME, sizeof FILE_NAME, "%s", argv[1]);   /* not there yet: a new one, saved there */
        bad = 0;
    }
    title();
    tools_follow();
    say(bad ? _("can't read that file") : NULL);
    sx_window_relayout(W);
    sx_main(A);
    return 0;
}
