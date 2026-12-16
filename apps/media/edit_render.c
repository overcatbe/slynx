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
    for (int i = 0; i < TL.rows[fv].n && !cw; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, TL.rows[fv].clips[i].file);
        media_size(path, TL.rows[fv].clips[i].stream, &cw, &ch);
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

/* half of the blend from row w's clip i into the next: as much as asked, as far as both recordings
 * reach past the cut (the first's after its end, the next's before its start); 0 none */
static double blend_half(const char *dir, const Row *w, int i)
{
    if (!tl_touches_next(w, i) || w->clips[i].blend <= 0)
        return 0;
    const Clip *a = &w->clips[i], *b = &w->clips[i + 1];
    char p[4400];
    snprintf(p, sizeof p, "%s/%s", dir, a->file);
    double h = a->blend / 2, after = media_length(p, w->kind, a->stream) - a->out;
    if (after < h)
        h = after;
    if (b->in < h)
        h = b->in;
    if (tl_clip_len(a) / 2 < h)
        h = tl_clip_len(a) / 2;
    if (tl_clip_len(b) / 2 < h)
        h = tl_clip_len(b) / 2;
    return h >= 0.02 ? h : 0;
}

/* a clip's fades on a piece of it (off: where the piece starts in it, never part way into a fade) */
static void fades(FILE *g, const Clip *c, double off, double d, int video)
{
    double len = tl_clip_len(c);
    if (c->fade_in > 0 && off < c->fade_in - 1e-4) {
        double st = off < 0 ? -off : 0;
        if (video)
            fprintf(g, ",fade=t=in:st=%.4f:d=%.4f:color=%s", st, c->fade_in, c->in_white ? "white" : "black");
        else
            fprintf(g, ",afade=t=in:st=%.4f:d=%.4f", st, c->fade_in);
    }
    double st = len - c->fade_out - off;
    if (c->fade_out > 0 && st < d) {
        if (st < 0)
            st = 0;
        if (video)
            fprintf(g, ",fade=t=out:st=%.4f:d=%.4f:color=%s", st, c->fade_out, c->out_white ? "white" : "black");
        else
            fprintf(g, ",afade=t=out:st=%.4f:d=%.4f", st, c->fade_out);
    }
}

double render_blend_half(const char *dir, const Row *w, int i)
{
    return blend_half(dir, w, i);
}

int render_play_solo(SxApp *app, const char *dir, double t, int row, void (*ended)(void *data), void *data)
{
    SOLO = row;
    int ok = render_play(app, dir, t, 0, 0, NULL, ended, data);
    SOLO = -1;
    return ok;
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
        if (!w->n || (SOLO < 0 && !w->on) || (SOLO >= 0 && r != SOLO) || (w->kind == ROW_VIDEO && !pic))
            continue;
        int video = w->kind == ROW_VIDEO;
        int pw = ww, ph = wh;           /* this strand's size: the canvas' */
        /* its blends: half of each (clip i into the next), as far as the recordings reach past the cut */
        static double half[MAX_CLIPS];
        for (int i = 0; i < w->n; i++)
            half[i] = blend_half(dir, w, i);
        /* a fade or a blend can't start part way: a row whose start (or end) falls in one is made
         * from that one's start (to its end), then trimmed */
        double r0 = t0, r1 = t1;
        for (int again = 1, guard = 0; again && guard < 8; guard++) {
            again = 0;
            for (int i = 0; i < w->n; i++) {
                const Clip *c = &w->clips[i];
                double cs = c->at, ce = cs + tl_clip_len(c);
                double zs[3] = { cs, ce - c->fade_out, ce - half[i] }, ze[3] = { cs + c->fade_in, ce, ce + half[i] };
                for (int z = 0; z < 3; z++) {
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
        int k = 0, last = -1;           /* the clip the piece before was */
        double cur = r0;
        char lab[32];
        for (int i = 0; i <= w->n && k < 2 * MAX_CLIPS; i++) {
            double s = r1, e = r1, off = 0, into = 0;
            const Clip *c = i < w->n ? &w->clips[i] : NULL;
            if (c) {
                double hb = i > 0 ? half[i - 1] : 0;    /* blended from the one before */
                s = c->at - hb, e = c->at + tl_clip_len(c) + half[i], off = -hb;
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
                    fprintf(g, "color=c=black@0.0:s=%dx%d:r=%d:d=%.4f,format=yuva420p,setsar=1[%s];", pw, ph, FPS,
                            d, lab);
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
            if (video && media_size(path, c->stream, &sw, &shh) && sw > 0 && shh > 0) {
                double x, y, pw2, ph2;
                tl_place(r, c, sw, shh, pw, ph, &x, &y, &pw2, &ph2);
                double x0 = x > 0 ? x : 0, y0 = y > 0 ? y : 0;
                double x1 = x + pw2 < pw ? x + pw2 : pw, y1 = y + ph2 < ph ? y + ph2 : ph;
                if (x1 - x0 < 2 || y1 - y0 < 2) {   /* all of it off the canvas: as a gap */
                    snprintf(lab, sizeof lab, "r%dp%d", r, k++);
                    fprintf(g, "color=c=black@0.0:s=%dx%d:r=%d:d=%.4f,format=yuva420p,setsar=1[%s];", pw, ph,
                            FPS, d, lab);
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
            }
            addf(a, "-ss");
            addf(a, "%.4f", c->in + off);
            addf(a, "-t");
            addf(a, "%.4f", d);
            add(a, "-i");
            add(a, path);
            snprintf(lab, sizeof lab, "r%dp%d", r, k);
            plen[k] = d, pinto[k++] = into;
            char fade[32];                  /* a picture's line: how much of it shows */
            snprintf(fade, sizeof fade, "o%d_%d", r, i);
            if (video && vw) {
                fprintf(g, "[%d:v:%d]setpts=PTS-STARTPTS,crop=%d:%d:%d:%d,scale=%d:%d,setsar=1,fps=%d,", in, c->stream,
                        cwid, chei, cx, cy, vw, vh, FPS);
                if (c->n_keys)
                    alpha_cmds(g, c, off, d, fade);
                fprintf(g, "format=yuva420p");
                fades(g, c, off, d, 1);
                fprintf(g, ",pad=%d:%d:%d:%d:color=black@0.0,trim=duration=%.4f,settb=1/%d[%s];", pw, ph, ox, oy, d,
                        FPS, lab);
            } else if (video) {             /* its size not known yet: fitted, in the middle */
                fprintf(g, "[%d:v:%d]setpts=PTS-STARTPTS,scale=%d:%d:force_original_aspect_ratio=decrease", in,
                        c->stream, pw, ph);
                fades(g, c, off, d, 1);
                fprintf(g, ",pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black@0.0,setsar=1,fps=%d,format=yuva420p,"
                           "trim=duration=%.4f,settb=1/%d[%s];",
                        pw, ph, FPS, d, FPS, lab);
            } else {
                fprintf(g, "[%d:a:%d]asetpts=PTS-STARTPTS,aresample=48000", in, c->stream);
                clean_chain(g, w);      /* on it as recorded (as its noise was measured) */
                fprintf(g, ",aformat=sample_fmts=fltp:channel_layouts=stereo");
                volume_expr(g, c, off);
                fades(g, c, off, d, 0);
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
                fprintf(g, "concat=n=%d:v=1:a=0%s[r%d];", k, tail, r);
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
                else
                    fprintf(g, "[%s][r%dp%d]concat=n=2:v=%d:a=%d[%s];", acc, r, j, video, !video, nx);
                alen += plen[j] - D;
                snprintf(acc, sizeof acc, "%s", nx);
            }
            if (video)
                fprintf(g, "[%s]null%s[r%d];", acc, tail, r);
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
            if (TL.rows[r].kind == ROW_AUDIO && TL.rows[r].on && TL.rows[r].n)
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
