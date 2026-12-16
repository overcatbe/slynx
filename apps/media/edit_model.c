/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The timeline: rows of clips, the changes made to it, undo, and its file.
 *
 * The file (slynxmedia.edit in the project folder), plain text, a line each:
 *   camera = bottom-right 25
 *   format = 16:9                              (as-recorded, 16:9, 9:16, 1:1)
 *   row video on 100 Screen
 *   clip AT IN OUT STREAM Recording 1.mkv      (seconds; the track's number among its kind)
 *   place X Y SIZE                             (the clip above, placed by hand: its middle, its size)
 * Clips belong to the row above them. */
#define _GNU_SOURCE
#include "edit.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Timeline TL;

static const char *const CORNER_NAME[N_CORNERS] = { "top-left", "top-right", "bottom-left", "bottom-right" };
static const char *const FORMAT_KEY[N_FMT] = { "as-recorded", "16:9", "9:16", "1:1" };

const char *tl_format_name(int f)
{
    static const char *const N[N_FMT] = { N_("As recorded"), N_("16:9 (YouTube)"), N_("9:16 (Shorts, Reels)"),
                                          N_("1:1 (square)") };
    return f >= 0 && f < N_FMT ? _(N[f]) : "";
}

/* what Copy took: clips and their rows, times from the earliest one's start */
static struct {
    int row;
    Clip c;
} COPIED[MAX_CLIPS];
static int N_COPIED;

void tl_clear(void)
{
    memset(&TL, 0, sizeof TL);
    TL.corner = CORNER_BR, TL.cam_pct = 25;
}

double tl_clip_len(const Clip *c)
{
    return c->out - c->in;
}

double tl_key_line(const Clip *c, double t)
{
    if (!c->n_keys)
        return 0;
    if (t <= c->keys[0].t)
        return c->keys[0].v;
    for (int i = 1; i < c->n_keys; i++)
        if (t < c->keys[i].t) {
            const Key *a = &c->keys[i - 1], *b = &c->keys[i];
            return b->t - a->t < 1e-6 ? b->v : a->v + (b->v - a->v) * (t - a->t) / (b->t - a->t);
        }
    return c->keys[c->n_keys - 1].v;
}

double tl_clip_level(int kind, const Clip *c, double t)
{
    if (kind == ROW_VIDEO)
        return c->n_keys ? tl_key_line(c, t) : 1;
    double db = c->gain + tl_key_line(c, t);
    return db < GAIN_MIN ? GAIN_MIN : db > GAIN_MAX ? GAIN_MAX : db;
}

/* the part a … b (from its start) of a clip's line, then from 0: the points in it, and where it
 * crosses a and b (its shape stays) */
static void keys_part(Clip *c, double a, double b)
{
    if (!c->n_keys)
        return;
    Key k[MAX_KEYS];
    int n = 0;
    k[n++] = (Key) { 0, tl_key_line(c, a) };
    for (int i = 0; i < c->n_keys && n < MAX_KEYS - 1; i++)
        if (c->keys[i].t > a + 1e-4 && c->keys[i].t < b - 1e-4)
            k[n++] = (Key) { c->keys[i].t - a, c->keys[i].v };
    k[n++] = (Key) { b - a, tl_key_line(c, b) };
    memcpy(c->keys, k, sizeof k[0] * (size_t) n);
    c->n_keys = n;
}

int tl_touches_next(const Row *w, int i)
{
    return i >= 0 && i + 1 < w->n && fabs(w->clips[i].at + tl_clip_len(&w->clips[i]) - w->clips[i + 1].at) < 0.002;
}

int tl_fade_selected(int out, double len, int white)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            Clip *c = &TL.rows[r].clips[i];
            if (!c->sel)
                continue;
            double room = tl_clip_len(c) - (out ? c->fade_in : c->fade_out);     /* both fit in it */
            double l = len < room ? len : room > 0 ? room : 0;
            if (out)
                c->fade_out = l, c->out_white = white;
            else
                c->fade_in = l, c->in_white = white;
            n++;
        }
    return n;
}

int tl_blend_selected(double len)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            if (TL.rows[r].clips[i].sel && (tl_touches_next(&TL.rows[r], i) || len == 0)) {
                TL.rows[r].clips[i].blend = len;
                n++;
            }
    return n;
}

int tl_gain_selected(double db)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n && TL.rows[r].kind == ROW_AUDIO; i++) {
            Clip *c = &TL.rows[r].clips[i];
            if (!c->sel)
                continue;
            c->gain += db;
            c->gain = c->gain < GAIN_MIN ? GAIN_MIN : c->gain > GAIN_MAX ? GAIN_MAX : c->gain;
            n++;
        }
    return n;
}

double tl_end(void)
{
    double e = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (c->at + tl_clip_len(c) > e)
                e = c->at + tl_clip_len(c);
        }
    return e;
}

Row *tl_row(int kind, const char *name)
{
    for (int r = 0; r < TL.n_rows; r++)
        if (TL.rows[r].kind == kind && !strcmp(TL.rows[r].name, name))
            return &TL.rows[r];
    if (TL.n_rows >= MAX_ROWS)
        return NULL;
    int at = TL.n_rows;                 /* video rows first, then sound rows */
    if (kind == ROW_VIDEO)
        for (at = 0; at < TL.n_rows && TL.rows[at].kind == ROW_VIDEO; at++)
            ;
    memmove(&TL.rows[at + 1], &TL.rows[at], sizeof TL.rows[0] * (size_t) (TL.n_rows - at));
    Row *w = &TL.rows[at];
    memset(w, 0, sizeof *w);
    w->kind = kind, w->on = 1, w->vol = 100;
    snprintf(w->name, sizeof w->name, "%s", name);
    TL.n_rows++;
    return w;
}

static int by_at(const void *a, const void *b)
{
    double x = ((const Clip *) a)->at, y = ((const Clip *) b)->at;
    return x < y ? -1 : x > y;
}

static void sort_row(Row *w)
{
    qsort(w->clips, (size_t) w->n, sizeof w->clips[0], by_at);
}

/* ---- the file ---- */
static char *to_text(void)
{
    char *buf = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&buf, &n);
    if (!f)
        return NULL;
    fprintf(f, "# slynxmedia: the timeline (the recordings themselves are never changed)\n");
    fprintf(f, "camera = %s %d\n", CORNER_NAME[TL.corner], TL.cam_pct);
    fprintf(f, "format = %s\n", FORMAT_KEY[TL.format]);
    for (int r = 0; r < TL.n_rows; r++) {
        const Row *w = &TL.rows[r];
        fprintf(f, "row %s %s %d %s\n", w->kind == ROW_VIDEO ? "video" : "sound", w->on ? "on" : "off", w->vol,
                w->name);
        if (w->clean || w->floor < 0)
            fprintf(f, "clean%s%s%s floor=%.1f\n", w->clean & CLEAN_HUM ? " hum" : "",
                    w->clean & CLEAN_NOISE ? " noise" : "", w->clean & CLEAN_LEVEL ? " level" : "", w->floor);
        for (int i = 0; i < w->n; i++) {
            const Clip *c = &w->clips[i];
            fprintf(f, "clip %.4f %.4f %.4f %d %s\n", c->at, c->in, c->out, c->stream, c->file);
            if (c->placed)
                fprintf(f, "place %.5f %.5f %.5f\n", c->px, c->py, c->scale);
            if (c->gain != 0)
                fprintf(f, "gain %.2f\n", c->gain);
            for (int k = 0; k < c->n_keys; k++)
                fprintf(f, "key %.4f %.4f\n", c->keys[k].t, c->keys[k].v);
            if (c->fade_in > 0)
                fprintf(f, "fade in %.3f %s\n", c->fade_in, c->in_white ? "white" : "black");
            if (c->fade_out > 0)
                fprintf(f, "fade out %.3f %s\n", c->fade_out, c->out_white ? "white" : "black");
            if (c->blend > 0)
                fprintf(f, "blend %.3f\n", c->blend);
        }
    }
    fclose(f);
    return buf;
}

static void from_text(const char *text)
{
    tl_clear();
    Row *w = NULL;
    const char *pos = text;
    char line[1024];
    while (sx_next_line(&pos, line, sizeof line)) {
        char kind[16], on[8], name[96] = "";
        int vol, k;
        Clip c = { 0 };
        if (!strncmp(line, "camera = ", 9)) {
            char cn[32];
            int pct;
            if (sscanf(line + 9, "%31s %d", cn, &pct) == 2) {
                for (int i = 0; i < N_CORNERS; i++)
                    if (!strcmp(cn, CORNER_NAME[i]))
                        TL.corner = i;
                TL.cam_pct = pct > 5 && pct < 100 ? pct : 25;
            }
        } else if (!strncmp(line, "format = ", 9)) {
            for (int i = 0; i < N_FMT; i++)
                if (!strcmp(line + 9, FORMAT_KEY[i]))
                    TL.format = i;
        } else if (w && w->n && sscanf(line, "place %lf %lf %lf", &c.px, &c.py, &c.scale) == 3) {
            Clip *last = &w->clips[w->n - 1];
            if (c.scale > 0.01 && c.scale < 100 && fabs(c.px) < 10 && fabs(c.py) < 10)
                last->placed = 1, last->px = c.px, last->py = c.py, last->scale = c.scale;
        } else if (w && w->n && sscanf(line, "gain %lf", &c.gain) == 1) {
            w->clips[w->n - 1].gain = c.gain < GAIN_MIN ? GAIN_MIN : c.gain > GAIN_MAX ? GAIN_MAX : c.gain;
        } else if (w && w->n && sscanf(line, "key %lf %lf", &c.px, &c.py) == 2) {
            Clip *last = &w->clips[w->n - 1];
            if (last->n_keys < MAX_KEYS && c.px >= 0 && c.px <= tl_clip_len(last) + 1e-3 &&
                (!last->n_keys || c.px >= last->keys[last->n_keys - 1].t))
                last->keys[last->n_keys++] = (Key) { c.px, c.py };
        } else if (w && w->n && !strncmp(line, "fade ", 5)) {
            Clip *last = &w->clips[w->n - 1];
            char io[8] = "", col[8] = "";
            double l = 0;
            if (sscanf(line + 5, "%7s %lf %7s", io, &l, col) >= 2 && l > 0 && l <= tl_clip_len(last)) {
                if (!strcmp(io, "in"))
                    last->fade_in = l, last->in_white = !strcmp(col, "white");
                else if (!strcmp(io, "out"))
                    last->fade_out = l, last->out_white = !strcmp(col, "white");
            }
        } else if (w && w->n && sscanf(line, "blend %lf", &c.px) == 1) {
            w->clips[w->n - 1].blend = c.px > 0 && c.px < 10 ? c.px : 0;
        } else if (w && !strncmp(line, "clean", 5)) {
            w->clean = (strstr(line, " hum") ? CLEAN_HUM : 0) | (strstr(line, " noise") ? CLEAN_NOISE : 0) |
                       (strstr(line, " level") ? CLEAN_LEVEL : 0);
            const char *fl = strstr(line, " floor=");
            double v = fl ? atof(fl + 7) : 0;
            w->floor = v < -20 && v > -100 ? v : 0;
        } else if (sscanf(line, "row %15s %7s %d %n", kind, on, &vol, &k) == 3 && TL.n_rows < MAX_ROWS) {
            snprintf(name, sizeof name, "%s", line + k);
            w = &TL.rows[TL.n_rows++];
            memset(w, 0, sizeof *w);
            w->kind = !strcmp(kind, "video") ? ROW_VIDEO : ROW_AUDIO;
            w->on = strcmp(on, "off") != 0;
            w->vol = vol >= 0 && vol <= 400 ? vol : 100;
            snprintf(w->name, sizeof w->name, "%s", name);
        } else if (w && sscanf(line, "clip %lf %lf %lf %d %n", &c.at, &c.in, &c.out, &c.stream, &k) == 4 &&
                   w->n < MAX_CLIPS && c.out > c.in) {
            snprintf(c.file, sizeof c.file, "%s", line + k);
            w->clips[w->n++] = c;
        }
    }
    for (int r = 0; r < TL.n_rows; r++)
        sort_row(&TL.rows[r]);
}

int tl_load(const char *path)
{
    N_COPIED = 0;                       /* another project's clips don't paste here (undo keeps them) */
    FILE *f = fopen(path, "re");
    if (!f) {
        tl_clear();
        return 0;
    }
    char *buf = NULL;
    size_t cap = 0;
    ssize_t len = getdelim(&buf, &cap, 0, f);
    fclose(f);
    from_text(len > 0 ? buf : "");
    free(buf);
    return 1;
}

int tl_save(const char *path)
{
    char *t = to_text();
    if (!t)
        return 0;
    char tmp[4200];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "we");
    int ok = f && fputs(t, f) >= 0;
    if (f)
        ok = fclose(f) == 0 && ok;
    free(t);
    return ok && rename(tmp, path) == 0;     /* never half a file */
}

/* ---- undo ---- */
#define MAX_UNDO 300
static char *UNDO[MAX_UNDO], *REDO[MAX_UNDO];
static int N_UNDO, N_REDO;

static void push(char **stack, int *n, char *s)
{
    if (*n == MAX_UNDO) {
        free(stack[0]);
        memmove(stack, stack + 1, sizeof stack[0] * (MAX_UNDO - 1));
        (*n)--;
    }
    stack[(*n)++] = s;
}

void tl_snap(void)
{
    char *s = to_text();
    if (!s)
        return;
    push(UNDO, &N_UNDO, s);
    while (N_REDO)
        free(REDO[--N_REDO]);
}

int tl_undo(void)
{
    if (!N_UNDO)
        return 0;
    char *now = to_text();
    if (now)
        push(REDO, &N_REDO, now);
    char *s = UNDO[--N_UNDO];
    from_text(s);
    free(s);
    return 1;
}

int tl_redo(void)
{
    if (!N_REDO)
        return 0;
    char *now = to_text();
    if (now)
        push(UNDO, &N_UNDO, now);
    char *s = REDO[--N_REDO];
    from_text(s);
    free(s);
    return 1;
}

void tl_undo_clear(void)
{
    while (N_UNDO)
        free(UNDO[--N_UNDO]);
    while (N_REDO)
        free(REDO[--N_REDO]);
}

/* ---- cutting ---- */
#define EPS 0.02                        /* closer than this to an edge: no cut there */

static int split_row(Row *w, double t)
{
    for (int i = 0; i < w->n; i++) {
        Clip *c = &w->clips[i];
        double end = c->at + tl_clip_len(c);
        if (t > c->at + EPS && t < end - EPS && w->n < MAX_CLIPS) {
            Clip b = *c;
            double len = tl_clip_len(c), cut = t - c->at;
            c->out = c->in + cut;
            b.in = c->out, b.at = t, b.sel = 0;
            keys_part(c, 0, cut);       /* each keeps its part of the line */
            keys_part(&b, cut, len);
            c->fade_out = 0, c->blend = 0;      /* the start's fade in, the end's fade out and blend */
            b.fade_in = 0;
            if (c->fade_in > cut)
                c->fade_in = cut;
            if (b.fade_out > len - cut)
                b.fade_out = len - cut;
            memmove(&w->clips[i + 2], &w->clips[i + 1], sizeof w->clips[0] * (size_t) (w->n - i - 1));
            w->clips[i + 1] = b;
            w->n++;
            return 1;
        }
    }
    return 0;
}

int tl_split_all(double t)
{
    int would = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            would |= t > c->at + EPS && t < c->at + tl_clip_len(c) - EPS;
        }
    if (!would)
        return 0;
    tl_snap();
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        n += split_row(&TL.rows[r], t);
    return n;
}

int tl_split_row(int r, double t)
{
    if (r < 0 || r >= TL.n_rows)
        return 0;
    Row copy = TL.rows[r];
    if (!split_row(&copy, t))
        return 0;
    tl_snap();
    return split_row(&TL.rows[r], t);
}

void tl_select_none(void)
{
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            TL.rows[r].clips[i].sel = 0;
}

int tl_selected(void)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            n += TL.rows[r].clips[i].sel;
    return n;
}

int tl_delete_selected(void)
{
    if (!tl_selected())
        return 0;
    tl_snap();
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++) {
        Row *w = &TL.rows[r];
        int k = 0;
        for (int i = 0; i < w->n; i++)
            if (w->clips[i].sel)
                n++;
            else
                w->clips[k++] = w->clips[i];
        w->n = k;
    }
    return n;
}

/* ---- copy and paste ---- */
int tl_copy(void)
{
    double first = -1;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (c->sel && (first < 0 || c->at < first))
                first = c->at;
        }
    if (first < 0)
        return 0;
    N_COPIED = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            if (TL.rows[r].clips[i].sel) {
                COPIED[N_COPIED].row = r;
                COPIED[N_COPIED].c = TL.rows[r].clips[i];
                COPIED[N_COPIED].c.at -= first;
                N_COPIED++;
            }
    return N_COPIED;
}

int tl_copied(void)
{
    return N_COPIED;
}

/* [a, b) of one row made empty: what's in it away, what reaches into it shortened (a clip
 * over all of it: in two) */
static void clear_span(Row *w, double a, double b)
{
    Clip out[MAX_CLIPS];
    int k = 0;
    for (int i = 0; i < w->n && k < MAX_CLIPS; i++) {
        Clip c = w->clips[i];
        double s = c.at, e = s + tl_clip_len(&c);
        if (e <= a + 1e-6 || s >= b - 1e-6) {
            out[k++] = c;
            continue;
        }
        if (s < a - 1e-3) {             /* its start stays */
            Clip l = c;
            l.out = l.in + (a - s);
            keys_part(&l, 0, a - s);
            l.fade_out = 0, l.blend = 0;
            if (l.fade_in > a - s)
                l.fade_in = a - s;
            out[k++] = l;
        }
        if (e > b + 1e-3 && k < MAX_CLIPS) {    /* its end stays */
            keys_part(&c, b - s, e - s);
            c.fade_in = 0;
            if (c.fade_out > e - b)
                c.fade_out = e - b;
            c.in += b - s, c.at = b;
            out[k++] = c;
        }
    }
    memcpy(w->clips, out, sizeof out[0] * (size_t) k);
    w->n = k;
}

int tl_paste(double t)
{
    if (!N_COPIED)
        return 0;
    tl_snap();
    tl_select_none();
    int n = 0;
    for (int i = 0; i < N_COPIED; i++) {
        if (COPIED[i].row >= TL.n_rows)
            continue;
        Row *w = &TL.rows[COPIED[i].row];
        Clip c = COPIED[i].c;
        c.at += t;
        clear_span(w, c.at, c.at + tl_clip_len(&c));
        if (w->n >= MAX_CLIPS)
            continue;
        c.sel = 1;
        w->clips[w->n++] = c;
        sort_row(w);
        n++;
    }
    return n;
}

/* ---- moving ---- */
static int overlaps(const Row *w, const Clip *c, double at)
{
    double s = at, e = at + tl_clip_len(c);
    for (int i = 0; i < w->n; i++) {
        const Clip *o = &w->clips[i];
        if (o == c || o->sel)
            continue;
        if (s < o->at + tl_clip_len(o) - 1e-6 && e > o->at + 1e-6)
            return 1;
    }
    return 0;
}

int tl_move_selected(double dt)
{
    if (!tl_selected() || dt == 0)
        return 0;
    for (int r = 0; r < TL.n_rows; r++)        /* would every one fit? */
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (c->sel && (c->at + dt < -1e-6 || overlaps(&TL.rows[r], c, c->at + dt)))
                return 0;
        }
    for (int r = 0; r < TL.n_rows; r++) {
        for (int i = 0; i < TL.rows[r].n; i++)
            if (TL.rows[r].clips[i].sel) {
                TL.rows[r].clips[i].at += dt;
                if (TL.rows[r].clips[i].at < 0)
                    TL.rows[r].clips[i].at = 0;
            }
        sort_row(&TL.rows[r]);
    }
    return 1;
}

void tl_move_row(int from, int to)
{
    static Row keep;
    if (from == to || from < 0 || to < 0 || from >= TL.n_rows || to >= TL.n_rows)
        return;
    keep = TL.rows[from];
    if (from < to)
        memmove(&TL.rows[from], &TL.rows[from + 1], sizeof TL.rows[0] * (size_t) (to - from));
    else
        memmove(&TL.rows[to + 1], &TL.rows[to], sizeof TL.rows[0] * (size_t) (from - to));
    TL.rows[to] = keep;
}

void tl_remove_row(int r)
{
    if (r < 0 || r >= TL.n_rows)
        return;
    memmove(&TL.rows[r], &TL.rows[r + 1], sizeof TL.rows[0] * (size_t) (TL.n_rows - r - 1));
    TL.n_rows--;
}

int tl_move_selected_rows(int d)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++) {      /* would every one fit there? */
        int out = 0, in = 0;
        for (int i = 0; i < TL.rows[r].n; i++)
            out += TL.rows[r].clips[i].sel;
        if (r - d >= 0 && r - d < TL.n_rows)
            for (int i = 0; i < TL.rows[r - d].n; i++)
                in += TL.rows[r - d].clips[i].sel;
        if (TL.rows[r].n - out + in > MAX_CLIPS)
            return 0;
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (!c->sel)
                continue;
            int to = r + d;
            if (to < 0 || to >= TL.n_rows || TL.rows[to].kind != TL.rows[r].kind ||
                overlaps(&TL.rows[to], c, c->at))
                return 0;
            n++;
        }
    }
    if (!n || !d)
        return 0;
    Clip *moving = malloc(sizeof *moving * (size_t) n);
    int *to = malloc(sizeof *to * (size_t) n);
    if (!moving || !to) {
        free(moving), free(to);
        return 0;
    }
    int k = 0;
    for (int r = 0; r < TL.n_rows; r++) {      /* out of their rows … */
        Row *w = &TL.rows[r];
        int j = 0;
        for (int i = 0; i < w->n; i++)
            if (w->clips[i].sel)
                moving[k] = w->clips[i], to[k++] = r + d;
            else
                w->clips[j++] = w->clips[i];
        w->n = j;
    }
    for (int i = 0; i < k; i++) {               /* … into the others */
        Row *w = &TL.rows[to[i]];
        w->clips[w->n++] = moving[i];
    }
    for (int r = 0; r < TL.n_rows; r++)
        sort_row(&TL.rows[r]);
    free(moving), free(to);
    return 1;
}

double tl_snap_time(double t, double playhead, double tol, int skip_selected)
{
    double best = t, bd = tol;
    double cand[2];
    if (fabs(t - playhead) < bd)
        best = playhead, bd = fabs(t - playhead);
    if (fabs(t) < bd)
        best = 0, bd = fabs(t);
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (skip_selected && c->sel)
                continue;
            cand[0] = c->at, cand[1] = c->at + tl_clip_len(c);
            for (int k = 0; k < 2; k++)
                if (fabs(t - cand[k]) < bd)
                    best = cand[k], bd = fabs(t - cand[k]);
        }
    return best;
}

/* ---- the picture ---- */
int tl_first_video(void)
{
    for (int r = 0; r < TL.n_rows; r++)
        if (TL.rows[r].kind == ROW_VIDEO && TL.rows[r].n)
            return r;
    return -1;
}

void tl_place(int r, const Clip *c, int sw, int sh, double cw, double ch, double *x, double *y, double *w, double *h)
{
    if (sw <= 0 || sh <= 0)
        sw = 16, sh = 9;
    /* as big as fits */
    double fw = cw, fh = cw * sh / sw;
    if (fh > ch)
        fh = ch, fw = ch * sw / sh;
    double cx = 0.5, cy = 0.5, s = 1;
    if (c->placed) {
        cx = c->px, cy = c->py, s = c->scale;
    } else if (r != tl_first_video()) { /* a camera: its corner, its width a part of the canvas' */
        double ww = cw * TL.cam_pct / 100, hh = ww * sh / sw, m = cw / 50;
        s = ww / fw;
        double left = TL.corner == CORNER_TL || TL.corner == CORNER_BL ? m : cw - ww - m;
        double top = TL.corner == CORNER_TL || TL.corner == CORNER_TR ? m : ch - hh - m;
        cx = (left + ww / 2) / cw, cy = (top + hh / 2) / ch;
    }
    *w = fw * s, *h = fh * s;
    *x = cx * cw - *w / 2, *y = cy * ch - *h / 2;
}

void tl_fix_place(int r, Clip *c, int sw, int sh, double cw, double ch)
{
    if (c->placed)
        return;
    double x, y, w, h;
    tl_place(r, c, sw, sh, cw, ch, &x, &y, &w, &h);
    double fw = cw, fh = cw * (sh > 0 ? sh : 9) / (sw > 0 ? sw : 16);
    if (fh > ch)
        fw = ch * (sw > 0 ? sw : 16) / (sh > 0 ? sh : 9);
    c->placed = 1, c->px = (x + w / 2) / cw, c->py = (y + h / 2) / ch, c->scale = w / fw;
}
