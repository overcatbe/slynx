/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The finished picture and sound, built by ffmpeg straight from the timeline: one graph for a still
 * (the preview at the playhead), for playing (small, in real time, the sound to the speakers) and
 * for the export (full size, into a file).
 *
 * Each row that's on becomes one strand: its clips from the time asked on (each its own input,
 * -ss/-t, so only that part is read), the gaps between them see-through or silent. A picture row's
 * strand is as big as the canvas (the format's size, or the first recording's): each clip in it at
 * its place and size (tl_place), only the part that's on the canvas taken and scaled. The strands
 * lie on a black canvas, the first row lowest. The sound rows, each at its volume, are mixed. Rows
 * switched off aren't read at all. */
#define _GNU_SOURCE
#include "edit.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FPS 30

/* ---- a growing argument list ---- */
typedef struct {
    char **v;
    int n, cap;
} Argv;

static void add(Argv *a, const char *s)
{
    if (a->n + 2 > a->cap) {
        int cap = a->cap ? a->cap * 2 : 64;
        char **v = realloc(a->v, sizeof *v * (size_t) cap);
        if (!v)
            return;
        a->v = v, a->cap = cap;
    }
    a->v[a->n++] = strdup(s);
    a->v[a->n] = NULL;
}

static void addf(Argv *a, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void addf(Argv *a, const char *fmt, ...)
{
    char b[4400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    add(a, b);
}

static void argv_free(Argv *a)
{
    for (int i = 0; i < a->n; i++)
        free(a->v[i]);
    free(a->v);
    memset(a, 0, sizeof *a);
}

/* ---- the export's formats ---- */
static const struct {
    const char *name, *ext, *key;
    int video;                          /* 1 a video; 0 the sound only */
    const char *audio;                  /* the sound's encoder; "opus": libopus */
} FORMATS[N_EX] = {
    [EX_MP4] = { N_("MP4 (H.264 + Opus)"), "mp4", "mp4", 1, "opus" },
    [EX_MP4_MP3] = { N_("MP4 (H.264 + MP3, for old devices)"), "mp4", "mp4-mp3", 1, "libmp3lame" },
    [EX_MKV] = { N_("MKV (H.264 + Opus)"), "mkv", "mkv", 1, "opus" },
    [EX_WEBM] = { N_("WebM (AV1 + Opus, small)"), "webm", "webm", 1, "opus" },
    [EX_MP3] = { N_("Sound only: MP3"), "mp3", "mp3", 0, "libmp3lame" },
    [EX_OPUS] = { N_("Sound only: Opus"), "opus", "opus", 0, "opus" },
    [EX_FLAC] = { N_("Sound only: FLAC (lossless)"), "flac", "flac", 0, "flac" },
    [EX_WAV] = { N_("Sound only: WAV (uncompressed)"), "wav", "wav", 0, "pcm_s16le" },
};

const char *export_name(int f)
{
    return _(FORMATS[f].name);
}

const char *export_ext(int f)
{
    return FORMATS[f].ext;
}

const char *export_key(int f)
{
    return FORMATS[f].key;
}

int export_is_video(int f)
{
    return FORMATS[f].video;
}

int export_works(int f)
{
    const char *au = FORMATS[f].audio;
    if (!strcmp(au, "opus") && strcmp(rec_audio_encoder(), "libopus"))
        return 0;
    if (!strcmp(au, "libmp3lame") && !rec_has_mp3())
        return 0;
    if (f == EX_WEBM)
        return *rec_av1_encoder() != 0;
    return !FORMATS[f].video || *rec_video_encoder();
}

static ExportOpts XO;                   /* the export being built */
static int SOLO = -1;                   /* playing one sound row alone (the cleaning's Listen) */
static const char *XVENC;               /* its video encoder */

/* ---- the graph ---- */
enum { R_STILL, R_PLAY, R_EXPORT };

typedef struct {
    int has_video, has_audio;
    int cw, ch;                         /* the canvas */
    int ow, oh;                         /* what comes out (still / play: fitted; export: the canvas) */
} Shape;

static int even(int v)
{
    return v < 2 ? 2 : v & ~1;
}

int render_canvas(const char *dir, int *w, int *h)
{
    int fv = tl_first_video();
    if (fv < 0)
        return 0;
    static const int SIZE[N_FMT][2] = { { 0, 0 }, { 1920, 1080 }, { 1080, 1920 }, { 1080, 1080 } };
    if (TL.format > FMT_AS_RECORDED && TL.format < N_FMT) {
        *w = SIZE[TL.format][0], *h = SIZE[TL.format][1];
        return 1;
    }
    int cw = 0, ch = 0;
    char path[4400];
    for (int still = 0; still < 2 && !cw; still++)  /* the first video's size; only pictures: the first's */
        for (int i = 0; i < TL.rows[fv].n && !cw; i++) {
            const Clip *c = &TL.rows[fv].clips[i];
            snprintf(path, sizeof path, "%s/%s", dir, c->file);
            if (media_is_picture(c->file) == still && media_size(path, c->stream, &cw, &ch) && still) {
                int most = cw > ch ? cw : ch;       /* a photo's are far more than a video's */
                if (most > 1920)
                    cw = (int) (cw * 1920.0 / most + 0.5), ch = (int) (ch * 1920.0 / most + 0.5);
            }
        }
    *w = even(cw > 0 ? cw : 1280), *h = even(ch > 0 ? ch : 720);
    return 1;
}

/* a sound clip's volume from off seconds into it on (t: the piece's own time, from 0): its gain,
 * bent by its points; "" when it's as recorded */
static void volume_expr(FILE *g, const Clip *c, double off)
{
    if (!c->n_keys) {
        if (c->gain <= GAIN_MIN + 0.01)
            fprintf(g, ",volume=0");
        else if (c->gain != 0)
            fprintf(g, ",volume=%.2fdB", c->gain);
        return;
    }
    /* dB(t) = gain + the line: straight between the points, flat before the first and after the last */
    fprintf(g, ",volume=eval=frame:volume='if(lte(%.2f+", c->gain);
    const char *T = "(t+%.4f)";
    char tt[32];
    snprintf(tt, sizeof tt, T, off);
    int n = c->n_keys;
    for (int i = 0; i < n; i++) {
        const Key *a = &c->keys[i];
        if (i == 0)
            fprintf(g, "if(lt(%s,%.4f),%.4f,", tt, a->t, a->v);
        if (i + 1 < n) {
            const Key *b = &c->keys[i + 1];
            double dt = b->t - a->t > 1e-6 ? b->t - a->t : 1e-6;
            fprintf(g, "if(lt(%s,%.4f),%.4f+(%.4f)*(%s-%.4f)/%.6f,", tt, b->t, a->v, b->v - a->v, tt, a->t, dt);
        }
    }
    fprintf(g, "%.4f", c->keys[n - 1].v);
    for (int i = 0; i < n; i++)
        fprintf(g, ")");
    /* the same once more for the factor (an expression has no variables to keep it in) */
    fprintf(g, ",%.2f),0,pow(10,(%.2f+", GAIN_MIN, c->gain);
    for (int i = 0; i < n; i++) {
        const Key *a = &c->keys[i];
        if (i == 0)
            fprintf(g, "if(lt(%s,%.4f),%.4f,", tt, a->t, a->v);
        if (i + 1 < n) {
            const Key *b = &c->keys[i + 1];
            double dt = b->t - a->t > 1e-6 ? b->t - a->t : 1e-6;
            fprintf(g, "if(lt(%s,%.4f),%.4f+(%.4f)*(%s-%.4f)/%.6f,", tt, b->t, a->v, b->v - a->v, tt, a->t, dt);
        }
    }
    fprintf(g, "%.4f", c->keys[n - 1].v);
    for (int i = 0; i < n; i++)
        fprintf(g, ")");
    fprintf(g, ")/20))'");
}

/* a picture clip that fades by its points: how much of it shows, set as it plays (sendcmd: a
 * straight stretch per interval); name: its colorchannelmixer */
static void alpha_cmds(FILE *g, const Clip *c, double off, double d, const char *name)
{
    fprintf(g, "format=gbrap,sendcmd=c='");
    double lo = -off;                   /* the clip's start, in the piece's time */
    const Key *k = c->keys;
    int n = c->n_keys;
    fprintf(g, "0-%.4f [expr] colorchannelmixer@%s aa %.4f;", (lo + k[0].t > 0 ? lo + k[0].t : 0) + 1e-3, name,
            k[0].v);
    for (int i = 0; i + 1 < n; i++) {
        double s = lo + k[i].t, e = lo + k[i + 1].t;
        if (e <= 0 || s >= d)
            continue;
        /* TI runs 0 … 1 over the interval; an interval cut at 0 starts part way */
        double s0 = s < 0 ? 0 : s, f0 = e - s > 1e-6 ? (s0 - s) / (e - s) : 0;
        double v0 = k[i].v + (k[i + 1].v - k[i].v) * f0;
        fprintf(g, "%.4f-%.4f [expr] colorchannelmixer@%s aa %.4f+(%.4f)*TI;", s0, e, name, v0, k[i + 1].v - v0);
    }
    double last = lo + k[n - 1].t;
    fprintf(g, "%.4f-%.4f [expr] colorchannelmixer@%s aa %.4f;',", last > 0 ? last : 0, d + 10, name, k[n - 1].v);
    fprintf(g, "colorchannelmixer@%s=aa=%.4f,", name, tl_key_line(c, off));
}

/* a sound row's cleaning, on each clip as recorded (before its gain, so the measured noise floor
 * holds) */
static void clean_chain(FILE *g, const Row *w)
{
    if (w->clean & CLEAN_HUM)           /* rumble away, then the mains hum and its overtones */
        fprintf(g, ",%s", CLEAN_HUM_FILTER);
    if (w->clean & CLEAN_NOISE) {       /* steady hiss and fans: 12 dB less, at the track's noise floor */
        double nf = w->floor < -20 ? w->floor : -40;
        fprintf(g, ",afftdn=nr=12:nf=%.1f", nf < -80 ? -80 : nf);
    }
    if (w->clean & CLEAN_LEVEL)         /* loud and quiet speech evened out */
        fprintf(g, ",speechnorm=e=6:r=0.0001:l=1");
}

/* a sound row's tone: its lows and highs cut (24 dB an octave), its line by Fourier (firequalizer; a
 * tenth of a second deep, so it follows the line in the bass too). In time to the sample */
static void tone_chain(FILE *g, const Row *w)
{
    if (w->cut_lo > 0)
        fprintf(g, ",highpass=f=%.1f,highpass=f=%.1f", w->cut_lo, w->cut_lo);
    if (w->cut_hi > 0)
        fprintf(g, ",lowpass=f=%.1f,lowpass=f=%.1f", w->cut_hi, w->cut_hi);
    const Key *k = w->tone;
    int n = w->n_tone, bent = 0;
    for (int i = 0; i < n; i++)
        bent |= fabs(k[i].v) > 0.05;
    if (!bent)
        return;
    fprintf(g, ",firequalizer=zero_phase=on:delay=0.1:gain='if(lte(f,%.1f),%.2f,", k[0].t, k[0].v);
    for (int i = 1; i < n; i++)         /* as tl_tone */
        fprintf(g, "if(lt(f,%.1f),%.2f+(%.2f)*log(f/%.1f)/%.6f,", k[i].t, k[i - 1].v, k[i].v - k[i - 1].v, k[i - 1].t,
                log(k[i].t / k[i - 1].t));
    fprintf(g, "%.2f", k[n - 1].v);
    for (int i = 0; i < n; i++)
        fputc(')', g);
    fprintf(g, "',atrim=start=0,asetpts=PTS-STARTPTS");
}

void render_clean_text(const Row *w, char *out, size_t n)
{
    char *t = NULL;
    size_t l = 0;
    FILE *g = open_memstream(&t, &l);
    if (g) {
        clean_chain(g, w);
        fclose(g);
    }
    snprintf(out, n, "%s", t && *t ? t + 1 : "");       /* (without the comma before it) */
    free(t);
}

/* half of the blend from row w's clip i into the next; 0 none */
static double blend_half(const Row *w, int i)
{
    double l = tl_touches_next(w, i) ? tl_blend(w, i, EDGE_CUT) : 0;
    return l >= 0.04 ? l / 2 : 0;
}

/* clip i and the next don't cover just the same: somewhere one shows and the other doesn't */
static int covers_differ(const char *dir, const Row *w, int i)
{
    const Clip *a = &w->clips[i], *b = &w->clips[i + 1];
    char p[4400];
    int aw = 0, ah = 0, bw = 0, bh = 0;
    if (media_is_picture(a->file) || media_is_picture(b->file) || a->n_keys || b->n_keys || a->n_moves || b->n_moves || a->mask || b->mask ||
        a->placed != b->placed ||
        (a->placed && (a->px != b->px || a->py != b->py || a->scale != b->scale || a->angle != b->angle)))
        return 1;
    snprintf(p, sizeof p, "%s/%s", dir, a->file);
    media_size(p, a->stream, &aw, &ah);
    snprintf(p, sizeof p, "%s/%s", dir, b->file);
    media_size(p, b->stream, &bw, &bh);
    return (long) aw * bh != (long) bw * ah;        /* another shape */
}

/* a picture's or a sound's way in (out), from st on, len long */
static void fade_one(FILE *g, int video, int out, double st, double len, int how)
{
    const char *io = out ? "out" : "in";
    if (!video)
        fprintf(g, ",afade=t=%s:st=%.4f:d=%.4f", io, st, len);
    else if (how == HOW_CLEAR)          /* what's below shows through */
        fprintf(g, ",fade=t=%s:st=%.4f:d=%.4f:alpha=1", io, st, len);
    else
        fprintf(g, ",fade=t=%s:st=%.4f:d=%.4f:color=%s", io, st, len, how == HOW_WHITE ? "white" : "black");
}

/* a blend through black or white across a cut: each clip's own half of it, to and from that colour
 * (no overlap, and only where the pictures are: a camera's corner, not the whole canvas) */
typedef struct {
    double in, out;                     /* seconds (0 none) */
    int in_how, out_how;
} Dip;

/* a clip's fades on a piece of it (off: where the piece starts in it, never part way into a fade) */
static void fades(FILE *g, const Clip *c, double off, double d, int video, const Dip *dip)
{
    double len = tl_clip_len(c);
    for (int k = 0; k < 2; k++) {       /* its own, then the cut's */
        double l = k ? dip->in : c->fade_in;
        if (l > 0 && off < l - 1e-4)
            fade_one(g, video, 0, off < 0 ? -off : 0, l, k ? dip->in_how : c->in_how);
    }
    for (int k = 0; k < 2; k++) {
        double l = k ? dip->out : c->fade_out, st = len - l - off;
        if (l > 0 && st < d)
            fade_one(g, video, 1, st < 0 ? 0 : st, l, k ? dip->out_how : c->out_how);
    }
}

int render_play_solo(SxApp *app, const char *dir, double t, int row, void (*ended)(void *data), void *data)
{
    SOLO = row;
    int ok = render_play(app, dir, t, 0, 0, NULL, ended, data);
    SOLO = -1;
    return ok;
}

/* a turned picture on the canvas (pw × ph): the part of the recording that can be seen (only that is
 * taken, so a big one costs no more than the canvas), scaled, turned, and where that goes */
typedef struct {
    int cx, cy, cw, ch;                 /* taken from the recording */
    int vw, vh;                         /* scaled to */
    int quarter;                        /* 1 … 3 quarter turns clockwise, 0: any angle */
    double rad;
    int tw, th;                         /* turned: its size */
    int bx, by, bw, bh;                 /* of that, what's on the canvas */
    int ox, oy;                         /* and where there */
} Turned;

#define TURN_RIM 2                      /* see-through rim round it while it turns: smooth edges */

/* x, y, w, h: where it would lie straight (tl_place); 0: all of it off the canvas */
static int turned(double deg, int sw, int sh, int pw, int ph, double x, double y, double w, double h, Turned *t)
{
    memset(t, 0, sizeof *t);
    t->rad = deg * M_PI / 180;
    double q = deg / 90;
    if (fabs(q - lround(q)) < 1e-5)
        t->quarter = (int) ((lround(q) % 4 + 4) % 4);
    double co = cos(t->rad), si = sin(t->rad), mx = x + w / 2, my = y + h / 2;
    /* the canvas as the straight picture sees it (from its middle): its part of it */
    double u0 = 1e9, u1 = -1e9, v0 = 1e9, v1 = -1e9;
    for (int k = 0; k < 4; k++) {
        double dx = (k & 1 ? pw : 0) - mx, dy = (k & 2 ? ph : 0) - my;
        double u = dx * co + dy * si, v = -dx * si + dy * co;
        u0 = u < u0 ? u : u0, u1 = u > u1 ? u : u1, v0 = v < v0 ? v : v0, v1 = v > v1 ? v : v1;
    }
    u0 = u0 - 2 > -w / 2 ? u0 - 2 : -w / 2, u1 = u1 + 2 < w / 2 ? u1 + 2 : w / 2;
    v0 = v0 - 2 > -h / 2 ? v0 - 2 : -h / 2, v1 = v1 + 2 < h / 2 ? v1 + 2 : h / 2;
    if (u1 - u0 < 2 || v1 - v0 < 2)
        return 0;
    double kx = w / sw, ky = h / sh;    /* canvas pixels a picture pixel */
    t->cx = (int) ((u0 + w / 2) / kx) & ~1, t->cy = (int) ((v0 + h / 2) / ky) & ~1;
    t->cw = even((int) ceil((u1 + w / 2) / kx) - t->cx + 1), t->ch = even((int) ceil((v1 + h / 2) / ky) - t->cy + 1);
    if (t->cx + t->cw > sw)
        t->cw = even(sw - t->cx);
    if (t->cy + t->ch > sh)
        t->ch = even(sh - t->cy);
    t->vw = even((int) (t->cw * kx + 0.5)), t->vh = even((int) (t->ch * ky + 0.5));
    /* that part's middle, turned with the picture */
    double uc = (t->cx + t->cw / 2.0) * kx - w / 2, vc = (t->cy + t->ch / 2.0) * ky - h / 2;
    double gx = mx + uc * co - vc * si, gy = my + uc * si + vc * co;
    if (t->quarter) {
        t->tw = t->quarter & 1 ? t->vh : t->vw, t->th = t->quarter & 1 ? t->vw : t->vh;
    } else {
        double iw = t->vw + 2 * TURN_RIM, ih = t->vh + 2 * TURN_RIM;
        t->tw = even((int) ceil(iw * fabs(co) + ih * fabs(si)) + 1);
        t->th = even((int) ceil(iw * fabs(si) + ih * fabs(co)) + 1);
    }
    int left = (int) lround((gx - t->tw / 2.0) / 2) * 2, top = (int) lround((gy - t->th / 2.0) / 2) * 2;
    int x0 = left > 0 ? left : 0, y0 = top > 0 ? top : 0;
    int x1 = left + t->tw < pw ? left + t->tw : pw, y1 = top + t->th < ph ? top + t->th : ph;
    if (x1 - x0 < 2 || y1 - y0 < 2)
        return 0;
    t->bx = x0 - left, t->by = y0 - top, t->bw = x1 - x0, t->bh = y1 - y0;
    t->ox = x0, t->oy = y0;
    return 1;
}

static void turn_filters(FILE *g, const Turned *t, int rimmed)      /* rimmed: it has its rim (spread_colours) */
{
    if (t->quarter)                     /* exact, no pixel made up */
        fprintf(g, t->quarter == 1 ? ",transpose=clock" : t->quarter == 2 ? ",hflip,vflip" : ",transpose=cclock");
    else {
        if (!rimmed)
            fprintf(g, ",pad=iw+%d:ih+%d:%d:%d:color=black@0.0", 2 * TURN_RIM, 2 * TURN_RIM, TURN_RIM, TURN_RIM);
        fprintf(g, ",rotate=%.7f:ow=%d:oh=%d:c=black@0.0", t->rad, t->tw, t->th);
    }
    if (t->bw != t->tw || t->bh != t->th)
        fprintf(g, ",crop=%d:%d:%d:%d", t->bw, t->bh, t->bx, t->by);
}

/* ---- a picture that moves (its keys) ----
 * perspective takes the four corners of a raster to where they go, anew for each picture. The raster is
 * the canvas, or more of it (times) where the picture is shown bigger than that and has more to show, or
 * gets so small that it'd flicker */
typedef struct {
    int times, W, H;                    /* the raster: so many times the canvas */
    int vw, vh, ox, oy;                 /* the picture in it: its size, where */
    double fx, fy;                      /* raster pixels a pixel of it, at scale 1 */
} Moving;

static void moving(int r, const Clip *c, double off, double d, int sw, int sh, int pw, int ph, int mode, Moving *m)
{
    Clip one = *c;
    one.placed = 1, one.px = one.py = 0.5, one.scale = 1, one.angle = 0, one.n_moves = 0;
    double x, y, w, h, big = tl_move_at(c, off).scale, small = big, e = tl_move_at(c, off + d).scale;
    tl_place(r, &one, sw, sh, pw, ph, &x, &y, &w, &h);
    big = e > big ? e : big, small = e < small ? e : small;
    for (int i = 0; i < c->n_moves; i++)
        if (c->moves[i].t > off && c->moves[i].t < off + d) {
            big = c->moves[i].scale > big ? c->moves[i].scale : big;
            small = c->moves[i].scale < small ? c->moves[i].scale : small;
        }
    double want = big < sw / w ? big : sw / w;      /* what it has to show at its biggest */
    int most = mode == R_STILL ? 4 : 2;
    m->times = want > 1.05 ? (int) ceil(want - 0.05) : 1;
    if (small < want / 2 && m->times < 2)
        m->times = 2;
    m->times = m->times > most ? most : m->times;
    m->W = pw * m->times, m->H = ph * m->times;
    double q = want;
    q = q < (m->W - 4) / w ? q : (m->W - 4) / w;
    q = q < (m->H - 4) / h ? q : (m->H - 4) / h;
    m->vw = even((int) (w * q + 0.5)), m->vh = even((int) (h * q + 0.5));
    m->ox = (m->W - m->vw) / 2 & ~1, m->oy = (m->H - m->vh) / 2 & ~1;
    m->fx = w * m->times / m->vw, m->fy = h * m->times / m->vh;
}

/* a value over time (T: from the clip's start), straight between n points */
static void line_expr(FILE *g, const double *t, const double *v, int n)
{
    fprintf(g, "if(lt(T,%.5f),%.7f,", t[0], v[0]);
    for (int i = 1; i < n; i++)
        fprintf(g, "if(lt(T,%.5f),%.7f+(%.8f)*(T-%.5f),", t[i], v[i - 1], (v[i] - v[i - 1]) / (t[i] - t[i - 1]), t[i - 1]);
    fprintf(g, "%.7f", v[n - 1]);
    for (int i = 0; i < n; i++)
        fputc(')', g);
}

static void timed(FILE *g, const char *text, double off)        /* T: this picture's time in the clip */
{
    for (const char *p = text; *p; p++)
        if (*p == 'T')
            fprintf(g, "((on-1)/%d+(%.5f))", FPS, off);
        else
            fputc(*p, g);
}

/* ---- a clip's mask: how much of each pixel is in it, as a grey picture, made once; with keys it's
 * moved and sized for each picture (perspective, as the picture's own keys). It's laid on the picture
 * before that goes to its place, so it sticks to it */
static int UN_R = -1, UN_I = -1;

void render_unmasked(int r, int i)
{
    UN_R = r, UN_I = i;
}

static void mask_shape(FILE *g, int ellipse, double x, double y, double hw, double hh)  /* middle, half its size */
{
    hw = hw < 0.5 ? 0.5 : hw, hh = hh < 0.5 ? 0.5 : hh;
    if (ellipse)                        /* how far inside its line: by its slope there, smooth all round */
        fprintf(g, "st(0,(X+0.5-(%.4f))/%.4f);st(1,(Y+0.5-(%.4f))/%.4f);st(2,hypot(ld(0),ld(1)));"
                   "255*clip((1-ld(2))*ld(2)/max(hypot(ld(0)/%.4f,ld(1)/%.4f),0.000001)+0.5,0,1)", x, hw, y, hh, hw, hh);
    else
        fprintf(g, "255*clip(%.4f-abs(X+0.5-(%.4f)),0,1)*clip(%.4f-abs(Y+0.5-(%.4f)),0,1)", hw + 0.5, x, hh + 0.5, y);
}

/* on the strand being written (it ends with a comma, as it came): the picture is w × h now, its own
 * (0 … 1) across being ax wide from bx on, down ay from by on; seen: it has see-through parts itself */
static void mask_filters(FILE *g, const Clip *c, double off, double d, int seen, const char *lab, int w, int h, double ax,
                         double bx, double ay, double by)
{
    MaskAt m = tl_mask_at(c, off);
    int n = c->n_mask, moves = 0;
    for (int i = 0; i < n; i++) {
        const MaskAt *k = &c->mask_keys[i], e = tl_mask_at(c, off + d), *q = k->t > off && k->t < off + d ? k : &e;
        moves |= fabs(q->x - m.x) > 1e-5 || fabs(q->y - m.y) > 1e-5 || fabs(q->w - m.w) > 1e-5 || fabs(q->h - m.h) > 1e-5;
    }
    fprintf(g, "format=yuva420p[%sq];", lab);
    if (seen)
        fprintf(g, "[%sq]split[%su][%sp];[%sp]alphaextract[%sa];", lab, lab, lab, lab, lab);
    fprintf(g, "color=c=black:s=%dx%d:r=%d:d=0.04,format=gray,geq=lum='", w, h, FPS);
    double uw = w - 8, uh = h - 8;      /* moving: as big as the raster, its edge seen */
    if (moves)
        mask_shape(g, c->mask == MASK_ELLIPSE, w / 2.0, h / 2.0, uw / 2, uh / 2);
    else
        mask_shape(g, c->mask == MASK_ELLIPSE, m.x * ax + bx, m.y * ay + by, m.w * ax / 2, m.h * ay / 2);
    fprintf(g, "',settb=1/%d,loop=loop=-1:size=1:start=0,setpts=N,fps=%d", FPS, FPS);
    if (moves) {
        double t[MAX_MOVES], v[4][MAX_MOVES];
        for (int i = 0; i < n; i++) {
            const MaskAt *k = &c->mask_keys[i];
            t[i] = k->t, v[0][i] = k->x * ax + bx, v[1][i] = k->y * ay + by;
            v[2][i] = fmax(k->w * ax, 1) / uw, v[3][i] = fmax(k->h * ay, 1) / uh;
        }
        fprintf(g, ",perspective=sense=destination:eval=frame:interpolation=linear");
        for (int k = 0; k < 8; k++) {
            char *s = NULL;
            size_t l = 0;
            int yy = k & 1;
            FILE *e = open_memstream(&s, &l);
            if (!e)
                break;
            line_expr(e, t, v[yy], n);
            fputc('+', e);
            line_expr(e, t, v[2 + yy], n);
            fprintf(e, "*(%.4f)-0.5", yy ? (k & 4 ? h : 0) + 0.5 - h / 2.0 : (k & 2 ? w : 0) + 0.5 - w / 2.0);
            fclose(e);
            fprintf(g, ":%c%d='", yy ? 'y' : 'x', k / 2);
            timed(g, s, off);
            fputc('\'', g);
            free(s);
        }
    }
    fprintf(g, "[%sm];", lab);
    if (seen)                           /* what it lets through, and the mask */
        fprintf(g, "[%sa][%sm]blend=all_mode=multiply[%sn];[%su][%sn]alphamerge,", lab, lab, lab, lab, lab);
    else
        fprintf(g, "[%sq][%sm]alphamerge,", lab, lab);
}

/* one of a key's values over time (T: from the clip's start), straight between the keys */
static void move_expr(FILE *g, const Clip *c, int what, double times)
{
    int n = c->n_moves;
    double v[MAX_MOVES], t[MAX_MOVES];
    for (int i = 0; i < n; i++) {
        const Move *k = &c->moves[i];
        t[i] = k->t;
        v[i] = what == 0 ? k->px * times : what == 1 ? k->py * times : what == 2 ? log(k->scale) : k->angle * M_PI / 180;
        if (what == 3 && i)             /* the short way round */
            v[i] = v[i - 1] + tl_angle(k->angle - c->moves[i - 1].angle) * M_PI / 180;
    }
    line_expr(g, t, v, n);
}

static void move_filters(FILE *g, const Clip *c, double off, const Moving *m, int pw, int ph, int mode, int rim)
{
    char *t = NULL;
    size_t l = 0;
    fprintf(g, ",pad=%d:%d:%d:%d:color=black@0.0,perspective=sense=destination:eval=frame:interpolation=%s", m->W, m->H,
            m->ox - rim, m->oy - rim, mode == R_PLAY ? "linear" : "cubic");
    for (int k = 0; k < 8; k++) {       /* x0, y0 (top left), x1 (top right), x2 (bottom left), x3 */
        int yy = k & 1;
        /* (it counts pixels by their corners: half a pixel; and its pictures from 1) */
        double u = (k & 2 ? m->W : 0) + 0.5 - (m->ox + m->vw / 2.0), v = (k & 4 ? m->H : 0) + 0.5 - (m->oy + m->vh / 2.0);
        FILE *e = open_memstream(&t, &l);
        if (!e)
            return;
        fprintf(e, "st(0,");
        move_expr(e, c, yy, yy ? m->H : m->W);
        fprintf(e, ");st(1,exp(");
        move_expr(e, c, 2, 1);
        fprintf(e, "));st(2,");
        move_expr(e, c, 3, 1);
        if (yy)
            fprintf(e, ");ld(0)+ld(1)*((%.5f)*sin(ld(2))+(%.5f)*cos(ld(2)))-0.5", u * m->fx, v * m->fy);
        else
            fprintf(e, ");ld(0)+ld(1)*((%.5f)*cos(ld(2))-(%.5f)*sin(ld(2)))-0.5", u * m->fx, v * m->fy);
        fclose(e);
        fprintf(g, ":%c%d='", yy ? 'y' : 'x', k / 2);
        timed(g, t, off);
        fputc('\'', g);
        free(t), t = NULL;
    }
    if (m->times > 1)
        fprintf(g, ",scale=%d:%d:flags=area", pw, ph);
}

/* a still picture that's turned or moves: each pixel it's shown with is mixed from a few of its own, and the
 * see-through ones among them (inside it, and round it: rim of them) are black, a dark line along its edges.
 * So they get the colours next to them, as see-through as before. On the strand being written, its colours
 * still weighed (premultiplied); once, before the picture is shown again and again */
static void spread_colours(FILE *g, const char *l, int rim)
{
    fprintf(g, "pad=iw+%d:ih+%d:%d:%d:color=black@0.0,split=3[%sba][%sbb][%sbc];", 2 * rim, 2 * rim, rim, rim, l, l, l);
    fprintf(g, "[%sbb]format=gbrap16le,gblur=sigma=2:steps=2,unpremultiply=inplace=1,format=gbrap,colorchannelmixer=aa=0[%sbd];",
            l, l);
    fprintf(g, "[%sbc]alphaextract,lut=c0='if(val,255,0)',mergeplanes=0x00000000:gbrap[%sbe];", l, l);
    fprintf(g, "[%sba]unpremultiply=inplace=1[%sbf];[%sbd][%sbf][%sbe]maskedmerge,", l, l, l, l, l);
}

/* a title's picture for the canvas pw × ph: drawn as big as it's shown (at its biggest, with keys); while
 * it's worked on in steps of a fifth, so that not every little drag draws a new one */
static int words_file(int r, const Clip *c, int pw, int ph, int mode, char *path, size_t n, int *w, int *h)
{
    int ow, oh;
    double x, y, fw, fh, big = c->scale, k;
    if (!text_size(c, &ow, &oh))
        return 0;
    for (int i = 0; i < c->n_moves; i++)
        big = !i || c->moves[i].scale > big ? c->moves[i].scale : big;
    Clip one = *c;
    one.placed = 1, one.px = one.py = 0.5, one.scale = 1, one.n_moves = 0;
    tl_place(r, &one, ow, oh, pw, ph, &x, &y, &fw, &fh);
    k = fw * (c->placed || c->n_moves ? big : 1) / ow;
    if (mode != R_EXPORT)
        k = pow(1.2, ceil(log(k) / log(1.2) - 1e-6));
    k = k < 0.5 ? 0.5 : k;              /* small letters: drawn bigger and scaled, so they're spaced evenly */
    return text_file(c, k, path, n, w, h);
}

/* a time on the output's pictures (from r0 on). Every piece of a picture row starts and ends on one:
 * each rounded by itself, they ran away from the sound, a bit more with every cut */
static double on_frame(double r0, double t)
{
    return r0 + (double) lround((t - r0) * FPS) / FPS;
}

/* is row r in it: switched on and not empty; Listen: that one row alone, switched on or not */
static int row_in(int r)
{
    return TL.rows[r].n && (SOLO >= 0 ? r == SOLO : TL.rows[r].on);
}

/* fills a (the inputs, -filter_complex); sh: what comes out; 0: nothing to show */
static int build(Argv *a, const char *dir, double t0, double t1, int mode, int fw, int fh, Shape *sh)
{
    memset(sh, 0, sizeof *sh);
    char *graph = NULL;
    size_t glen = 0;
    FILE *g = open_memstream(&graph, &glen);
    if (!g)
        return 0;
    double span = t1 - t0;
    int in = 0, pic = 0, n_au = 0;
    char path[4400];
    /* a picture at all: a picture row that's on; the canvas */
    for (int r = 0; r < TL.n_rows; r++)
        if (TL.rows[r].kind == ROW_VIDEO && TL.rows[r].on && TL.rows[r].n && SOLO < 0)
            pic = 1;
    if (pic && !render_canvas(dir, &sh->cw, &sh->ch))
        pic = 0;
    /* the size worked in: the export's full size; the preview's straight away (no full-size pictures
     * made only to be shrunk at the end) */
    int ww = sh->cw, wh = sh->ch;
    if (pic && mode != R_EXPORT) {
        double s = (double) fw / sh->cw < (double) fh / sh->ch ? (double) fw / sh->cw : (double) fh / sh->ch;
        ww = even((int) (sh->cw * s)), wh = even((int) (sh->ch * s));
    }
    for (int r = 0; r < TL.n_rows; r++) {
        const Row *w = &TL.rows[r];
        if (!row_in(r) || (w->kind == ROW_VIDEO && !pic))
            continue;
        int video = w->kind == ROW_VIDEO;
        int pw = ww, ph = wh;           /* this strand's size: the canvas' */
        /* its blends: half of each (clip i into the next); through black or white: each clip's own part */
        static double half[MAX_CLIPS];
        static Dip dip[MAX_CLIPS + 1];
        memset(dip, 0, sizeof dip);
        int weigh = 0;                  /* a blend of two that don't cover the same: their colours weighed by
                                         * how much they show, else black from the see-through parts gets in */
        for (int i = 0; i < w->n; i++) {
            half[i] = blend_half(w, i);
            if (video && half[i] > 0 && w->clips[i].blend_how == HOW_CLEAR && covers_differ(dir, w, i))
                weigh = 1;
            if (video && w->clips[i].blend_how != HOW_CLEAR && half[i] > 0) {
                dip[i].out = dip[i + 1].in = half[i];
                dip[i].out_how = dip[i + 1].in_how = w->clips[i].blend_how;
                half[i] = 0;
            }
        }
        /* a fade or a blend can't start part way: a row whose start (or end) falls in one is made
         * from that one's start (to its end), then trimmed */
        double r0 = t0, r1 = t1;
        for (int again = 1, guard = 0; again && guard < 8; guard++) {
            again = 0;
            for (int i = 0; i < w->n; i++) {
                const Clip *c = &w->clips[i];
                double cs = c->at, ce = cs + tl_clip_len(c);
                double zs[5] = { cs, ce - c->fade_out, ce - half[i], cs, ce - dip[i].out },
                       ze[5] = { cs + c->fade_in, ce, ce + half[i], cs + dip[i].in, ce };
                for (int z = 0; z < 5; z++) {
                    if (ze[z] - zs[z] < 1e-3)
                        continue;
                    if (r0 > zs[z] + 1e-4 && r0 < ze[z] - 1e-4)
                        r0 = zs[z], again = 1;
                    if (r1 > zs[z] + 1e-4 && r1 < ze[z] - 1e-4)
                        r1 = ze[z], again = 1;
                }
            }
        }
        if (r0 < 0)
            r0 = 0;
        /* its pieces from r0 to r1: clips (a blended one reaching into its neighbour) and gaps */
        static double plen[2 * MAX_CLIPS + 2], pinto[2 * MAX_CLIPS + 2];
        const char *wg = weigh ? ",format=gbrap,premultiply=inplace=1" : "";
        const char *un = weigh ? "unpremultiply=inplace=1,format=yuva420p," : "";
        int k = 0, last = -1;           /* the clip the piece before was */
        double cur = r0;
        char lab[32];
        for (int i = 0; i <= w->n && k < 2 * MAX_CLIPS; i++) {
            double s = r1, e = r1, off = 0, into = 0;
            const Clip *c = i < w->n ? &w->clips[i] : NULL;
            if (c) {
                double hb = i > 0 ? half[i - 1] : 0;    /* blended from the one before */
                s = c->at - hb, e = c->at + tl_clip_len(c) + half[i], off = -hb;
                if (video) {
                    double s1 = on_frame(r0, s);
                    off += s1 - s, s = s1, e = on_frame(r0, e);
                }
                if (e <= r0 + 1e-4 || s >= r1)
                    continue;
                if (s < r0)
                    off += r0 - s, s = r0;
                if (e > r1)
                    e = r1;
                if (hb > 0 && last == i - 1 && cur > s + 1e-4)
                    into = cur - s;     /* across the cut: both at once that long */
                else if (s < cur)
                    off += cur - s, s = cur;
            }
            if (s > cur + 1e-4) {       /* a gap before it */
                double d = s - cur;
                snprintf(lab, sizeof lab, "r%dp%d", r, k);
                plen[k] = d, pinto[k++] = 0;
                if (video)
                    fprintf(g, "color=c=black@0.0:s=%dx%d:r=%d:d=%.4f,format=yuva420p,setsar=1%s[%s];", pw, ph, FPS,
                            d, wg, lab);
                else
                    fprintf(g, "anullsrc=r=48000:cl=stereo,aformat=sample_fmts=fltp,atrim=duration=%.4f[%s];", d,
                            lab);
                cur = s;
                last = -1;
            }
            if (!c || e - s < 1e-3)
                continue;
            double d = e - s;
            snprintf(path, sizeof path, "%s/%s", dir, c->file);
            /* a picture: where it lies on the canvas, and the part of it that's on the canvas */
            int sw = 0, shh = 0, cx = 0, cy = 0, cwid = 0, chei = 0, vw = 0, vh = 0, ox = 0, oy = 0;
            Turned tu;
            Moving mo;
            static Clip still_one;
            int moves = video && tl_moving(c, off, off + d);
            if (video && c->n_moves && !moves) {    /* its keys, but none of their way in this piece: as it lies */
                still_one = tl_clip_at(c, off);
                c = &still_one;
            }
            int turns = video && !moves && c->placed && c->angle != 0;
            int words = video && tl_is_text(c);
            if (words && !words_file(r, c, pw, ph, mode, path, sizeof path, &sw, &shh)) {   /* no font, no room on the disk */
                snprintf(lab, sizeof lab, "r%dp%d", r, k);
                plen[k] = d, pinto[k++] = into;
                fprintf(g, "color=c=black@0.0:s=%dx%d:r=%d:d=%.4f,format=yuva420p,setsar=1%s[%s];", pw, ph, FPS, d, wg,
                        lab);
                cur = e;
                continue;
            }
            if (video && (words || media_size(path, c->stream, &sw, &shh)) && sw > 0 && shh > 0) {
                double x, y, pw2, ph2;
                tl_place(r, c, sw, shh, pw, ph, &x, &y, &pw2, &ph2);
                double x0 = x > 0 ? x : 0, y0 = y > 0 ? y : 0;
                double x1 = x + pw2 < pw ? x + pw2 : pw, y1 = y + ph2 < ph ? y + ph2 : ph;
                int seen = moves ? 1 : turns ? turned(c->angle, sw, shh, pw, ph, x, y, pw2, ph2, &tu) : x1 - x0 >= 2 && y1 - y0 >= 2;
                if (!seen) {            /* all of it off the canvas: as a gap */
                    snprintf(lab, sizeof lab, "r%dp%d", r, k);
                    plen[k] = d, pinto[k++] = into;
                    fprintf(g, "color=c=black@0.0:s=%dx%d:r=%d:d=%.4f,format=yuva420p,setsar=1%s[%s];", pw, ph,
                            FPS, d, wg, lab);
                    cur = e;
                    continue;
                }
                double kx = pw2 / sw, ky = ph2 / shh;   /* canvas pixels a picture pixel */
                cx = (int) ((x0 - x) / kx) & ~1, cy = (int) ((y0 - y) / ky) & ~1;
                cwid = even((int) ((x1 - x0) / kx + 0.5)), chei = even((int) ((y1 - y0) / ky + 0.5));
                if (cx + cwid > sw)
                    cwid = even(sw - cx);
                if (cy + chei > shh)
                    chei = even(shh - cy);
                ox = (int) x0 & ~1, oy = (int) y0 & ~1;
                vw = even((int) (x1 - x0 + 0.5)), vh = even((int) (y1 - y0 + 0.5));
                if (ox + vw > pw)
                    vw = even(pw - ox);
                if (oy + vh > ph)
                    vh = even(ph - oy);
                if (moves) {            /* all of it: where it goes comes after */
                    moving(r, c, off, d, sw, shh, pw, ph, mode, &mo);
                    cx = cy = 0, cwid = even(sw), chei = even(shh), vw = mo.vw, vh = mo.vh, ox = oy = 0;
                } else if (turns)
                    cx = tu.cx, cy = tu.cy, cwid = tu.cw, chei = tu.ch, vw = tu.vw, vh = tu.vh, ox = tu.ox, oy = tu.oy;
            }
            /* blended past what was recorded (two whole recordings side by side): its first picture
             * held before its start, its last one past its end; a sound is silent there */
            double from = c->in + off, head = from < -0.5 / FPS ? -from : 0, hold = 0;
            int still = video && media_is_picture(c->file);
            if (still)
                head = 0;
            else if (half[i] > 0) {
                double full = media_length(path, w->kind, c->stream);
                hold = (full > 0 && from + d > full ? from + d - full : 0) + 0.2;
            }
            if (!still) {
                addf(a, "-ss");
                addf(a, "%.4f", from < 0 ? 0 : from);
                addf(a, "-t");
                addf(a, "%.4f", d - head + (video ? 0.1 : 0));  /* (a bit more: its last picture is surely there) */
            }
            add(a, "-i");
            add(a, path);
            snprintf(lab, sizeof lab, "r%dp%d", r, k);
            plen[k] = d, pinto[k++] = into;
            char fade[32];                  /* a picture's line: how much of it shows */
            snprintf(fade, sizeof fade, "o%d_%d", r, i);
            if (video && vw) {
                int rim = still && !(words && !c->text_box) && (moves || (turns && !tu.quarter)) ? TURN_RIM : 0;
                if (words && !c->text_box)  /* (its see-through pixels have its letters' colour: nothing to weigh) */
                    fprintf(g, "[%d:v:%d]crop=%d:%d:%d:%d,scale=%d:%d,setsar=1,settb=1/%d,loop=loop=-1:size=1:start=0,"
                               "setpts=N,fps=%d,", in, c->stream, cwid, chei, cx, cy, vw, vh, FPS, FPS);
                else if (still) {       /* scaled once, then again and again (its colours weighed by how much
                                         * they show: no dark rim from its see-through pixels) */
                    fprintf(g, "[%d:v:%d]format=gbrap,crop=%d:%d:%d:%d,premultiply=inplace=1,scale=%d:%d,", in, c->stream,
                            cwid, chei, cx, cy, vw, vh);
                    if (rim)
                        spread_colours(g, lab, rim);
                    else
                        fprintf(g, "unpremultiply=inplace=1,");
                    fprintf(g, "setsar=1,settb=1/%d,loop=loop=-1:size=1:start=0,setpts=N,fps=%d,", FPS, FPS);
                } else
                    fprintf(g, "[%d:v:%d]setpts=PTS-STARTPTS,crop=%d:%d:%d:%d,scale=%d:%d,setsar=1,fps=%d,", in, c->stream,
                            cwid, chei, cx, cy, vw, vh, FPS);
                if (head > 1e-3 || hold > 0)
                    fprintf(g, "tpad=start_mode=clone:start_duration=%.4f:stop_mode=clone:stop_duration=%.4f,", head,
                            hold);
                if (c->mask && !(mode == R_STILL && r == UN_R && i == UN_I)) {
                    double kw = (double) vw / cwid, kh = (double) vh / chei;    /* (the part taken, as it's scaled) */
                    mask_filters(g, c, off, d, still, lab, vw + 2 * rim, vh + 2 * rim, sw * kw, rim - cx * kw, shh * kh,
                                 rim - cy * kh);
                }
                if (c->n_keys)
                    alpha_cmds(g, c, off, d, fade);
                fprintf(g, "format=yuva420p");
                fades(g, c, off, d, 1, &dip[i]);
                if (turns)
                    turn_filters(g, &tu, rim > 0);
                if (moves)
                    move_filters(g, c, off, &mo, pw, ph, mode, rim);
                fprintf(g, ",pad=%d:%d:%d:%d:color=black@0.0,trim=duration=%.4f%s,settb=1/%d[%s];", pw, ph, ox, oy, d,
                        wg, FPS, lab);
            } else if (video) {             /* its size not known yet: fitted, in the middle */
                fprintf(g, "[%d:v:%d]setpts=PTS-STARTPTS,scale=%d:%d:force_original_aspect_ratio=decrease,format=yuva420p",
                        in, c->stream, pw, ph);
                if (still)
                    fprintf(g, ",settb=1/%d,loop=loop=-1:size=1:start=0,setpts=N,fps=%d", FPS, FPS);
                fades(g, c, off, d, 1, &dip[i]);
                fprintf(g, ",pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black@0.0,setsar=1,fps=%d,format=yuva420p,"
                           "trim=duration=%.4f%s,settb=1/%d[%s];",
                        pw, ph, FPS, d, wg, FPS, lab);
            } else {
                fprintf(g, "[%d:a:%d]asetpts=PTS-STARTPTS,aresample=48000", in, c->stream);
                clean_chain(g, w);      /* on it as recorded (as its noise was measured) */
                tone_chain(g, w);
                fprintf(g, ",aformat=sample_fmts=fltp:channel_layouts=stereo");
                if (head > 1e-3)
                    fprintf(g, ",adelay=delays=%d:all=1", (int) lround(head * 1000));
                volume_expr(g, c, off);
                fades(g, c, off, d, 0, &dip[i]);
                fprintf(g, ",apad,atrim=duration=%.4f[%s];", d, lab);
            }
            in++;
            cur = e;
            last = i;
        }
        if (!k)
            continue;
        /* made from before t0: back to t0 */
        char tail[96] = "";
        if (r0 < t0 - 1e-4)
            snprintf(tail, sizeof tail, video ? ",trim=start=%.4f,setpts=PTS-STARTPTS" : ",atrim=start=%.4f,asetpts=PTS-STARTPTS",
                     t0 - r0);
        int blends = 0;
        for (int j = 0; j < k; j++)
            blends |= pinto[j] > 0;
        if (!blends) {
            for (int j = 0; j < k; j++)
                fprintf(g, "[r%dp%d]", r, j);
            if (video)
                fprintf(g, "concat=n=%d:v=1:a=0%s%s%s[r%d];", k, tail, weigh ? "," : "",
                        weigh ? "unpremultiply=inplace=1,format=yuva420p" : "", r);
            else
                fprintf(g, "concat=n=%d:v=0:a=1%s,volume=%.2f[r%d];", k, tail, w->vol / 100.0, r);
        } else {                        /* one after the other: across the cuts that blend, else joined */
            char acc[32], nx[32];
            snprintf(acc, sizeof acc, "r%dp0", r);
            double alen = plen[0];
            for (int j = 1; j < k; j++) {
                snprintf(nx, sizeof nx, "r%dx%d", r, j);
                double D = pinto[j];
                if (D > 0 && video)
                    fprintf(g, "[%s][r%dp%d]xfade=transition=fade:duration=%.4f:offset=%.4f[%s];", acc, r, j, D,
                            alen - D, nx);
                else if (D > 0)
                    fprintf(g, "[%s][r%dp%d]acrossfade=d=%.4f:c1=tri:c2=tri[%s];", acc, r, j, D, nx);
                else                    /* (concat counts in its own time base: xfade wants the pieces') */
                    fprintf(g, video ? "[%s][r%dp%d]concat=n=2:v=1:a=0,settb=1/%d[%s];"
                                     : "[%s][r%dp%d]concat=n=2:v=0:a=1,asettb=1/%d[%s];",
                            acc, r, j, video ? FPS : 48000, nx);
                alen += plen[j] - D;
                snprintf(acc, sizeof acc, "%s", nx);
            }
            if (video)
                fprintf(g, "[%s]%snull%s[r%d];", acc, un, tail, r);
            else
                fprintf(g, "[%s]anull%s,volume=%.2f[r%d];", acc, tail, w->vol / 100.0, r);
        }
        if (!video)
            n_au++;
    }
    if (!pic && !n_au) {
        fclose(g);
        free(graph);
        return 0;
    }
    /* the picture: the picture rows on a black canvas, the first lowest */
    if (pic) {
        char from[16], to[16];
        fprintf(g, "color=c=black:s=%dx%d:r=%d:d=%.4f,format=yuv420p,setsar=1[cv];", ww, wh, FPS, span);
        snprintf(from, sizeof from, "cv");
        int step = 0;
        for (int r = 0; r < TL.n_rows; r++)
            if (TL.rows[r].kind == ROW_VIDEO && TL.rows[r].on && TL.rows[r].n) {
                snprintf(to, sizeof to, "ov%d", step++);
                fprintf(g, "[%s][r%d]overlay=0:0:format=auto[%s];", from, r, to);
                snprintf(from, sizeof from, "%s", to);
            }
        if (mode == R_EXPORT) {         /* full size, or smaller as asked (its shorter side); as the encoder wants it */
            sh->ow = sh->cw, sh->oh = sh->ch;
            char sc[64] = "";
            int shorter = sh->cw < sh->ch ? sh->cw : sh->ch;
            if (XO.height > 0 && XO.height < shorter) {
                sh->ow = even(sh->cw * XO.height / shorter), sh->oh = even(sh->ch * XO.height / shorter);
                snprintf(sc, sizeof sc, "scale=%d:%d,", sh->ow, sh->oh);
            }
            int hw = XVENC && strstr(XVENC, "_vaapi") && *rec_video_device();
            fprintf(g, "[%s]%s%s[vout]", from, sc, hw ? "format=nv12,hwupload" : "format=yuv420p");
        } else {                        /* already fitted into fw × fh */
            sh->ow = ww, sh->oh = wh;
            fprintf(g, "[%s]format=bgra%s[vout]", from, mode == R_PLAY ? ",realtime" : "");
        }
        sh->has_video = 1;
    }
    if (n_au && mode != R_STILL) {
        fprintf(g, "%s", sh->has_video ? ";" : "");
        for (int r = 0; r < TL.n_rows; r++)
            if (TL.rows[r].kind == ROW_AUDIO && row_in(r))
                fprintf(g, "[r%d]", r);
        if (n_au > 1)
            fprintf(g, "amix=inputs=%d:normalize=0:duration=longest,", n_au);
        else
            fprintf(g, "anull,");
        if (mode == R_EXPORT && XO.loud)   /* even loudness: -14 LUFS, peaks under -1 dB */
            fprintf(g, "loudnorm=I=-14:TP=-1:LRA=11,aresample=48000,");
        fprintf(g, "atrim=duration=%.4f%s[aout]", span, mode == R_PLAY ? ",arealtime" : "");
        sh->has_audio = 1;
    }
    fclose(g);
    add(a, "-filter_complex");
    add(a, graph);
    free(graph);
    return 1;
}

/* the same, a still without the sound rows (they'd be strands nobody takes) */
static int build_still(Argv *a, const char *dir, double t, int fw, int fh, Shape *sh)
{
    int on[MAX_ROWS];
    for (int r = 0; r < TL.n_rows; r++) {
        on[r] = TL.rows[r].on;
        if (TL.rows[r].kind == ROW_AUDIO)
            TL.rows[r].on = 0;
    }
    double end = tl_end();
    double t1 = t + 1.0 < end ? t + 1.0 : end;
    if (t1 <= t + 0.01)
        t1 = t + 0.05;
    int ok = build(a, dir, t, t1, R_STILL, fw, fh, sh);
    for (int r = 0; r < TL.n_rows; r++)
        TL.rows[r].on = on[r];
    return ok;
}

/* ---- running ffmpeg ---- */
typedef struct {
    pid_t pid;
    int out, err;                       /* its stdout (pictures / progress), its stderr */
    int fw, fh;
    uint32_t *buf;
    size_t got;
    long frames;
    double t0, started;
    int has_video;
    void (*frame)(const uint32_t *px, int w, int h, void *data);
    void (*ended)(void *data);
    void (*progress)(double part, void *data);
    void (*done)(int ok, const char *why, void *data);
    void *data;
    char line[512];
    size_t ln;
    char errbuf[1024];
    size_t errn;
    double total;
    int stopped;
} Proc;

static SxApp *APP;
static Proc STILL, PLAY, EXPORT;
static int STILL_AGAIN;                 /* a still asked while one was being made: the newest wins */
static double STILL_T;
static int STILL_W, STILL_H;
static char STILL_DIR[4096];
static void (*STILL_FRAME)(const uint32_t *px, int w, int h, void *data);
static void *STILL_DATA;

static double mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + t.tv_nsec / 1e9;
}

static pid_t spawn(Argv *a, int *out, int *err)
{
    int po[2], pe[2];
    if (pipe2(po, O_CLOEXEC))
        return -1;
    if (pipe2(pe, O_CLOEXEC)) {
        close(po[0]), close(po[1]);
        return -1;
    }
    if (getenv("SLYNXMEDIA_DEBUG")) {
        for (int i = 0; a->v[i]; i++)
            fprintf(stderr, "%s%s", i ? " " : "", a->v[i]);
        fputc('\n', stderr);
    }
    pid_t p = fork();
    if (p == 0) {
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0);
        dup2(po[1], 1);
        dup2(pe[1], 2);
        sx_close_from(3);
        execvp("ffmpeg", a->v);
        _exit(127);
    }
    close(po[1]);
    close(pe[1]);
    if (p < 0) {
        close(po[0]), close(pe[0]);
        return -1;
    }
    fcntl(po[0], F_SETFL, O_NONBLOCK);
    fcntl(pe[0], F_SETFL, O_NONBLOCK);
    *out = po[0], *err = pe[0];
    return p;
}

static void proc_err(SxApp *app, void *data)
{
    (void) app;
    Proc *p = data;
    char b[512];
    ssize_t k = read(p->err, b, sizeof b);
    if (k <= 0) {
        if (k < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        sx_unwatch(APP, p->err);
        close(p->err);
        p->err = -1;
        return;
    }
    if (p->errn + (size_t) k >= sizeof p->errbuf)
        p->errn = 0;                    /* only the newest words matter */
    memcpy(p->errbuf + p->errn, b, (size_t) k);
    p->errn += (size_t) k;
    p->errbuf[p->errn] = 0;
}

static int proc_reap(Proc *p)           /* its exit code */
{
    if (p->out >= 0) {
        sx_unwatch(APP, p->out);
        close(p->out);
        p->out = -1;
    }
    if (p->err >= 0) {
        sx_unwatch(APP, p->err);
        close(p->err);
        p->err = -1;
    }
    int st = 0;
    if (p->pid > 0)
        while (waitpid(p->pid, &st, 0) < 0 && errno == EINTR)
            ;
    p->pid = 0;
    free(p->buf);
    p->buf = NULL;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void proc_kill(Proc *p)
{
    if (p->pid > 0)
        kill(p->pid, SIGKILL);
    proc_reap(p);
}

/* pictures coming: one frame at a time to frame() */
static int read_frames(Proc *p)         /* 0: it ended */
{
    size_t want = (size_t) p->fw * (size_t) p->fh * 4;
    for (;;) {
        ssize_t k = read(p->out, (char *) p->buf + p->got, want - p->got);
        if (k <= 0)
            return k < 0 && (errno == EAGAIN || errno == EINTR);
        p->got += (size_t) k;
        if (p->got < want)
            continue;
        p->got = 0;
        p->frames++;
        for (size_t i = 0; i < (size_t) p->fw * (size_t) p->fh; i++)
            p->buf[i] |= 0xff000000u;
        if (p->frame)
            p->frame(p->buf, p->fw, p->fh, p->data);
        if (p == &STILL)
            return 0;                   /* one is all a still wants */
    }
}

/* ---- a still ---- */
static void still_start(void);

static void still_out(SxApp *app, void *data)
{
    (void) app, (void) data;
    if (read_frames(&STILL))
        return;
    proc_kill(&STILL);
    if (STILL_AGAIN) {
        STILL_AGAIN = 0;
        still_start();
    }
}

static void still_start(void)
{
    Argv a = { 0 };
    add(&a, "ffmpeg");
    add(&a, "-nostdin");
    add(&a, "-hide_banner");
    add(&a, "-loglevel");
    add(&a, "error");
    Shape sh;
    if (build_still(&a, STILL_DIR, STILL_T, STILL_W, STILL_H, &sh) <= 0 || !sh.has_video) {
        argv_free(&a);
        if (STILL_FRAME)
            STILL_FRAME(NULL, 0, 0, STILL_DATA);    /* nothing to show there */
        return;
    }
    add(&a, "-map");
    add(&a, "[vout]");
    add(&a, "-frames:v");
    add(&a, "1");
    add(&a, "-f");
    add(&a, "rawvideo");
    add(&a, "-pix_fmt");
    add(&a, "bgra");
    add(&a, "-");
    memset(&STILL, 0, sizeof STILL);
    STILL.out = STILL.err = -1;
    STILL.fw = sh.ow, STILL.fh = sh.oh;
    STILL.buf = malloc((size_t) sh.ow * (size_t) sh.oh * 4);
    STILL.frame = STILL_FRAME, STILL.data = STILL_DATA;
    STILL.pid = STILL.buf ? spawn(&a, &STILL.out, &STILL.err) : -1;
    argv_free(&a);
    if (STILL.pid <= 0) {
        free(STILL.buf);
        STILL.buf = NULL, STILL.pid = 0;
        return;
    }
    sx_watch(APP, STILL.out, still_out, NULL);
    sx_watch(APP, STILL.err, proc_err, &STILL);
}

void render_still(SxApp *app, const char *dir, double t, int w, int h,
                  void (*frame)(const uint32_t *px, int w, int h, void *data), void *data)
{
    APP = app;
    STILL_T = t, STILL_W = w, STILL_H = h, STILL_FRAME = frame, STILL_DATA = data;
    snprintf(STILL_DIR, sizeof STILL_DIR, "%s", dir);
    if (STILL.pid > 0) {                /* one being made: this one right after it */
        STILL_AGAIN = 1;
        return;
    }
    still_start();
}

/* ---- playing ---- */
static int PLAY_TIMER = -1;

static void play_end(void)
{
    if (PLAY_TIMER >= 0)
        sx_after_cancel(APP, PLAY_TIMER), PLAY_TIMER = -1;
    if (PLAY.pid > 0 || PLAY.out >= 0)
        proc_kill(&PLAY);
    void (*ended)(void *) = PLAY.ended;
    void *d = PLAY.data;
    PLAY.ended = NULL;
    if (ended)
        ended(d);
}

static void play_out(SxApp *app, void *data)
{
    (void) app, (void) data;
    if (!read_frames(&PLAY))
        play_end();
}

static void play_tick(SxApp *app, void *data)  /* sound only: the time goes by the clock */
{
    (void) data;
    PLAY_TIMER = -1;
    if (PLAY.pid <= 0)
        return;
    int st;
    if (waitpid(PLAY.pid, &st, WNOHANG) == PLAY.pid) {
        PLAY.pid = 0;
        play_end();
        return;
    }
    PLAY_TIMER = sx_after(app, 100, play_tick, NULL);
}

int render_play(SxApp *app, const char *dir, double t, int w, int h,
                void (*frame)(const uint32_t *px, int w, int h, void *data), void (*ended)(void *data), void *data)
{
    APP = app;
    render_stop();
    double end = tl_end();
    if (t >= end - 0.05)
        return 0;
    Argv a = { 0 };
    add(&a, "ffmpeg");
    add(&a, "-nostdin");
    add(&a, "-hide_banner");
    add(&a, "-loglevel");
    add(&a, "error");
    Shape sh;
    if (build(&a, dir, t, end, R_PLAY, w, h, &sh) <= 0) {
        argv_free(&a);
        return 0;
    }
    if (sh.has_video) {
        add(&a, "-map");
        add(&a, "[vout]");
        add(&a, "-f");
        add(&a, "rawvideo");
        add(&a, "-pix_fmt");
        add(&a, "bgra");
        add(&a, "pipe:1");
    }
    if (sh.has_audio) {                 /* to the speakers, with little delay */
        add(&a, "-map");
        add(&a, "[aout]");
        add(&a, "-f");
        add(&a, "pulse");
        add(&a, "-buffer_duration");
        add(&a, "60");
        add(&a, "-name");
        add(&a, "slynxmedia");
        add(&a, _("Playing the timeline"));
    }
    memset(&PLAY, 0, sizeof PLAY);
    PLAY.out = PLAY.err = -1;
    PLAY.fw = sh.ow, PLAY.fh = sh.oh;
    PLAY.has_video = sh.has_video;
    PLAY.buf = sh.has_video ? malloc((size_t) sh.ow * (size_t) sh.oh * 4) : NULL;
    PLAY.frame = frame, PLAY.ended = ended, PLAY.data = data;
    PLAY.t0 = t, PLAY.started = mono();
    PLAY.pid = spawn(&a, &PLAY.out, &PLAY.err);
    argv_free(&a);
    if (PLAY.pid <= 0) {
        PLAY.pid = 0;
        free(PLAY.buf);
        PLAY.buf = NULL;
        return 0;
    }
    if (sh.has_video) {
        sx_watch(app, PLAY.out, play_out, NULL);
    } else {
        sx_unwatch(app, PLAY.out);
        PLAY_TIMER = sx_after(app, 100, play_tick, NULL);
    }
    sx_watch(app, PLAY.err, proc_err, &PLAY);
    return 1;
}

void render_stop(void)
{
    if (PLAY.pid > 0)
        play_end();
}

int render_playing(void)
{
    return PLAY.pid > 0;
}

double render_position(void)
{
    if (PLAY.has_video)
        return PLAY.t0 + (double) PLAY.frames / FPS;
    return PLAY.t0 + (mono() - PLAY.started);
}

/* ---- the export ---- */
static void export_line(const char *l)
{
    long long us;
    if (sscanf(l, "out_time_us=%lld", &us) == 1 && EXPORT.total > 0 && EXPORT.progress) {
        double part = us / 1e6 / EXPORT.total;
        EXPORT.progress(part < 0 ? 0 : part > 1 ? 1 : part, EXPORT.data);
    }
}

static void export_out(SxApp *app, void *data)
{
    (void) app, (void) data;
    char b[1024];
    for (;;) {
        ssize_t k = read(EXPORT.out, b, sizeof b);
        if (k < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (k <= 0)
            break;
        for (ssize_t i = 0; i < k; i++) {
            if (b[i] == '\n' || EXPORT.ln >= sizeof EXPORT.line - 1) {
                EXPORT.line[EXPORT.ln] = 0;
                export_line(EXPORT.line);
                EXPORT.ln = 0;
            } else {
                EXPORT.line[EXPORT.ln++] = b[i];
            }
        }
    }
    /* it ended */
    char why[600] = "";
    if (EXPORT.err >= 0)                /* what's left of its words */
        proc_err(app, &EXPORT);
    snprintf(why, sizeof why, "%.590s", EXPORT.errbuf);
    char *nl;
    while ((nl = strrchr(why, '\n')) && !nl[1])
        *nl = 0;
    char *last = strrchr(why, '\n');
    int stopped = EXPORT.stopped, code = proc_reap(&EXPORT);
    void (*done)(int, const char *, void *) = EXPORT.done;
    if (done)
        done(code == 0 && !stopped, stopped ? _("stopped") : last ? last + 1 : why, EXPORT.data);
}

int render_export(SxApp *app, const char *dir, const char *out, const ExportOpts *o,
                  void (*progress)(double part, void *data), void (*done)(int ok, const char *why, void *data),
                  void *data)
{
    APP = app;
    if (EXPORT.pid > 0 || o->fmt < 0 || o->fmt >= N_EX || !export_works(o->fmt))
        return 0;
    double end = tl_end();
    if (end <= 0.05)
        return 0;
    XO = *o;
    int video = FORMATS[o->fmt].video;
    XVENC = !video ? NULL : o->fmt == EX_WEBM ? rec_av1_encoder() : rec_video_encoder();
    Argv a = { 0 };
    add(&a, "ffmpeg");
    add(&a, "-nostdin");
    add(&a, "-hide_banner");
    add(&a, "-loglevel");
    add(&a, "error");
    add(&a, "-y");
    const char *dev = rec_video_device();
    if (XVENC && strstr(XVENC, "_vaapi") && *dev) {
        add(&a, "-init_hw_device");
        addf(&a, "vaapi=va:%s", dev);
        add(&a, "-filter_hw_device");
        add(&a, "va");
    }
    /* the sound only: the picture rows aren't even read */
    int on[MAX_ROWS];
    for (int r = 0; r < TL.n_rows; r++) {
        on[r] = TL.rows[r].on;
        if (!video && TL.rows[r].kind == ROW_VIDEO)
            TL.rows[r].on = 0;
    }
    Shape sh;
    int built = build(&a, dir, 0, end, R_EXPORT, 0, 0, &sh);
    for (int r = 0; r < TL.n_rows; r++)
        TL.rows[r].on = on[r];
    if (built <= 0 || (video && !sh.has_video) || (!video && !sh.has_audio)) {
        argv_free(&a);
        return 0;
    }
    if (sh.has_video) {
        add(&a, "-map");
        add(&a, "[vout]");
        add(&a, "-c:v");
        add(&a, XVENC);
        if (o->fmt == EX_WEBM) {        /* AV1: its own scale of quality */
            add(&a, "-qp");
            add(&a, "120");
        } else {
            const char *vo[12];
            int n = rec_video_options(vo);
            for (int i = 0; i < n; i++)
                add(&a, vo[i]);
        }
        add(&a, "-g");
        addf(&a, "%d", FPS * 2);
    }
    if (sh.has_audio) {
        const char *au = FORMATS[o->fmt].audio;
        add(&a, "-map");
        add(&a, "[aout]");
        add(&a, "-c:a");
        add(&a, !strcmp(au, "opus") ? "libopus" : au);
        if (!strcmp(au, "opus")) {
            add(&a, "-b:a");
            add(&a, video ? "192k" : "128k");
        } else if (!strcmp(au, "libmp3lame")) {
            add(&a, "-b:a");
            add(&a, "192k");
        }
    }
    if (!strcmp(FORMATS[o->fmt].ext, "mp4")) {     /* plays on the web before it's all there */
        add(&a, "-movflags");
        add(&a, "+faststart");
    }
    add(&a, "-progress");
    add(&a, "pipe:1");
    add(&a, "-nostats");
    add(&a, out);
    memset(&EXPORT, 0, sizeof EXPORT);
    EXPORT.out = EXPORT.err = -1;
    EXPORT.total = end;
    EXPORT.progress = progress, EXPORT.done = done, EXPORT.data = data;
    EXPORT.pid = spawn(&a, &EXPORT.out, &EXPORT.err);
    argv_free(&a);
    if (EXPORT.pid <= 0) {
        EXPORT.pid = 0;
        return 0;
    }
    sx_watch(app, EXPORT.out, export_out, NULL);
    sx_watch(app, EXPORT.err, proc_err, &EXPORT);
    return 1;
}

void render_export_stop(void)
{
    if (EXPORT.pid > 0) {
        EXPORT.stopped = 1;
        kill(EXPORT.pid, SIGINT);       /* its stdout ends: export_out does the rest */
    }
}

int render_exporting(void)
{
    return EXPORT.pid > 0;
}
