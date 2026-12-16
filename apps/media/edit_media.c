/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What the editor knows about the recordings, worked out by ffprobe and ffmpeg in the background
 * (two at a time) and kept while the project is open:
 *   the tracks (ffprobe: kind, name, size, length; the camera's place from the slynxmedia_camera tag)
 *   a sound track's loudness: 100 values a second (its peak in each 10 ms, 0 … 255)
 *   a picture track's small pictures: one every 2 s, 64 × 36, read from the keyframes only (fast) */
#define _GNU_SOURCE
#include "edit.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

/* ---- jobs: a program, its output collected, then done() ---- */
typedef struct Job {
    char *argv[32];
    char store[4096];
    void (*done)(int code, char *out, size_t len, void *data);
    void *data;
    pid_t pid;
    int fd;
    char *buf;
    size_t len, cap;
    struct Job *next;
} Job;

static SxApp *APP;
static Job *QUEUE, *RUNNING[2];

static void job_next(void);

static void job_read(SxApp *app, void *data)
{
    (void) app;
    Job *j = data;
    if (j->len + 65536 > j->cap) {
        size_t want = j->cap ? j->cap * 2 : 262144;
        char *b = realloc(j->buf, want);
        if (!b) {
            kill(j->pid, SIGKILL);
            return;
        }
        j->buf = b, j->cap = want;
    }
    ssize_t k = read(j->fd, j->buf + j->len, j->cap - j->len - 1);
    if (k > 0) {
        j->len += (size_t) k;
        return;
    }
    if (k < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    sx_unwatch(APP, j->fd);
    close(j->fd);
    int st = 0;
    while (waitpid(j->pid, &st, 0) < 0 && errno == EINTR)
        ;
    for (int i = 0; i < 2; i++)
        if (RUNNING[i] == j)
            RUNNING[i] = NULL;
    if (j->buf)
        j->buf[j->len] = 0;
    j->done(WIFEXITED(st) ? WEXITSTATUS(st) : -1, j->buf, j->len, j->data);
    free(j->buf);
    free(j);
    job_next();
}

static void job_start(Job *j)
{
    int p[2];
    if (pipe2(p, O_CLOEXEC)) {
        j->done(-1, NULL, 0, j->data);
        free(j);
        return;
    }
    pid_t pid = fork();
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 2);
        dup2(p[1], 1);
        sx_close_from(3);
        execvp(j->argv[0], j->argv);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        j->done(-1, NULL, 0, j->data);
        free(j);
        return;
    }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    j->pid = pid, j->fd = p[0];
    sx_watch(APP, j->fd, job_read, j);
}

static void job_next(void)
{
    for (int i = 0; i < 2; i++)
        if (!RUNNING[i] && QUEUE) {
            Job *j = QUEUE;
            QUEUE = j->next;
            RUNNING[i] = j;
            job_start(j);
        }
}

static void job(SxApp *app, const char *const *argv, void (*done)(int code, char *out, size_t len, void *data),
                void *data)
{
    APP = app;
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return;
    size_t used = 0;
    int n = 0;
    for (; argv[n] && n < 31; n++) {
        size_t l = strlen(argv[n]) + 1;
        if (used + l > sizeof j->store)
            break;
        memcpy(j->store + used, argv[n], l);
        j->argv[n] = j->store + used;
        used += l;
    }
    j->argv[n] = NULL;
    j->done = done, j->data = data;
    Job **e = &QUEUE;                   /* at the end of the queue */
    while (*e)
        e = &(*e)->next;
    *e = j;
    job_next();
}

/* ---- the tracks ---- */
typedef struct {
    char path[4200];
    Track t[16];
    int n;
} Known;
static Known KNOWN[64];
static int N_KNOWN;

typedef struct {
    char path[4200];
    void (*done)(int ok, const Track *t, int n, const char *cam, void *data);
    void *data;
} ProbeAsk;

static double hms(const char *s)        /* "00:00:05.539000000" */
{
    int h, m;
    double sec;
    return s && sscanf(s, "%d:%d:%lf", &h, &m, &sec) == 3 ? h * 3600 + m * 60 + sec : 0;
}

static void probed(int code, char *out, size_t len, void *data)
{
    ProbeAsk *p = data;
    Track t[16];
    int n = 0, nv = 0, na = 0;
    char cam[64] = "";
    SxJson *j = code == 0 && out ? sx_json_parse(out, len, NULL) : NULL;
    SxJson *st = sx_json_get(j, "streams");
    double fdur = atof(sx_json_str_or(sx_json_get(sx_json_get(j, "format"), "duration"), "0"));
    for (size_t i = 0; i < sx_json_len(st) && n < 16; i++) {
        SxJson *s = sx_json_at(st, i);
        const char *type = sx_json_str_or(sx_json_get(s, "codec_type"), "");
        int video = !strcmp(type, "video");
        if (!video && strcmp(type, "audio"))
            continue;
        if (video && sx_json_int(sx_json_get(sx_json_get(s, "disposition"), "attached_pic"), 0))
            continue;                   /* an mp3's cover: no picture track */
        Track *k = &t[n++];
        memset(k, 0, sizeof *k);
        k->kind = video ? ROW_VIDEO : ROW_AUDIO;
        k->nth = video ? nv++ : na++;
        SxJson *tags = sx_json_get(s, "tags");
        const char *title = sx_json_str(sx_json_get(tags, "title"));
        snprintf(k->title, sizeof k->title, "%s", title && *title ? title : video ? _("Picture") : _("Sound"));
        k->w = (int) sx_json_int(sx_json_get(s, "width"), 0);
        k->h = (int) sx_json_int(sx_json_get(s, "height"), 0);
        /* a phone's upright video: stored lying, with "turn it" beside it (ffmpeg turns it when it
         * reads it, so it's that size) */
        long rot = sx_json_int(sx_json_get(tags, "rotate"), 0);
        if (!rot && sx_json_str(sx_json_get(tags, "rotate")))
            rot = atol(sx_json_str(sx_json_get(tags, "rotate")));
        SxJson *sd = sx_json_get(s, "side_data_list");
        for (size_t q = 0; q < sx_json_len(sd) && !rot; q++)
            rot = (long) sx_json_int(sx_json_get(sx_json_at(sd, q), "rotation"), 0);
        if (video && (labs(rot) % 180) == 90) {
            int w = k->w;
            k->w = k->h, k->h = w;
        }
        k->dur = hms(sx_json_str(sx_json_get(tags, "DURATION")));
        if (k->dur <= 0)
            k->dur = atof(sx_json_str_or(sx_json_get(s, "duration"), "0"));
        if (k->dur <= 0)
            k->dur = fdur;
    }
    const char *c = sx_json_str(sx_json_get(sx_json_get(sx_json_get(j, "format"), "tags"), "SLYNXMEDIA_CAMERA"));
    if (c)
        snprintf(cam, sizeof cam, "%s", c);
    sx_json_free(j);
    if (n > 0) {                        /* kept: the sizes for the finished picture */
        Known *k = NULL;
        for (int i = 0; i < N_KNOWN && !k; i++)
            if (!strcmp(KNOWN[i].path, p->path))
                k = &KNOWN[i];
        if (!k && N_KNOWN < 64)
            k = &KNOWN[N_KNOWN++];
        if (k) {
            snprintf(k->path, sizeof k->path, "%s", p->path);
            memcpy(k->t, t, sizeof t);
            k->n = n;
        }
    }
    if (p->done)
        p->done(n > 0, t, n, cam, p->data);
    free(p);
}

void media_probe(SxApp *app, const char *path, void (*done)(int ok, const Track *t, int n, const char *cam,
                                                             void *data), void *data)
{
    ProbeAsk *p = calloc(1, sizeof *p);
    if (!p)
        return;
    snprintf(p->path, sizeof p->path, "%s", path);
    p->done = done, p->data = data;
    const char *argv[] = { "ffprobe", "-v", "error", "-show_entries",
                           "stream=codec_type,width,height,duration:stream_tags=title,DURATION,rotate:"
                           "stream_side_data=rotation:stream_disposition=attached_pic:format=duration:"
                           "format_tags=SLYNXMEDIA_CAMERA",
                           "-of", "json", path, NULL };
    job(app, argv, probed, p);
}

int media_is_file(const char *name)
{
    static const char *const EXT[] = { ".mkv", ".mka", ".flac", ".mp4", ".mov", ".m4v", ".webm", ".avi",
                                       ".mp3", ".m4a", ".aac", ".wav", ".ogg", ".oga", ".opus" };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof EXT / sizeof EXT[0]; i++)
        if (!strcasecmp(dot, EXT[i]))
            return 1;
    return 0;
}

double media_length(const char *path, int kind, int nth)
{
    for (int i = 0; i < N_KNOWN; i++)
        if (!strcmp(KNOWN[i].path, path))
            for (int k = 0; k < KNOWN[i].n; k++)
                if (KNOWN[i].t[k].kind == kind && KNOWN[i].t[k].nth == nth)
                    return KNOWN[i].t[k].dur;
    return 0;
}

int media_size(const char *path, int nth, int *w, int *h)
{
    for (int i = 0; i < N_KNOWN; i++)
        if (!strcmp(KNOWN[i].path, path))
            for (int k = 0; k < KNOWN[i].n; k++)
                if (KNOWN[i].t[k].kind == ROW_VIDEO && KNOWN[i].t[k].nth == nth && KNOWN[i].t[k].w > 0) {
                    *w = KNOWN[i].t[k].w, *h = KNOWN[i].t[k].h;
                    return 1;
                }
    return 0;
}

/* ---- waveforms and pictures ---- */
typedef struct {
    char path[4200];
    int kind, nth, state;               /* 0 asked, 1 there, 2 failed */
    unsigned char *peaks;
    uint32_t *thumbs;
    int n;
} Look;
static Look *LOOKS;
static int N_LOOKS, CAP_LOOKS;
static void (*CHANGED)(void *data);
static void *CHANGED_DATA;
static int GEN;                         /* media_forget counts up: a job of the project before finds out */
#define LOOK_TAG(i) ((intptr_t) GEN * 100000 + (i))

void media_on_changed(void (*fn)(void *data), void *data)
{
    CHANGED = fn, CHANGED_DATA = data;
}

static void looked(int code, char *out, size_t len, void *data)
{
    intptr_t tag = (intptr_t) data;
    int i = (int) (tag % 100000);
    if (tag / 100000 != GEN || i >= N_LOOKS)
        return;                         /* another project's by now */
    Look *l = &LOOKS[i];
    l->state = 2;
    if (code == 0 && out && len) {
        if (l->kind == ROW_AUDIO) {     /* 4000 samples a second, s16: a peak each 40 */
            const int16_t *s = (const int16_t *) out;
            size_t ns = len / 2, nb = ns / 40;
            l->peaks = malloc(nb ? nb : 1);
            for (size_t b = 0; l->peaks && b < nb; b++) {
                int m = 0;
                for (int k = 0; k < 40; k++) {
                    int v = abs(s[b * 40 + (size_t) k]);
                    if (v > m)
                        m = v;
                }
                l->peaks[b] = (unsigned char) (sqrt(m / 32768.0) * 255);   /* quiet parts still seen */
            }
            l->n = (int) nb;
            l->state = l->peaks ? 1 : 2;
        } else {
            size_t one = THUMB_W * THUMB_H * 4, nf = len / one;
            l->thumbs = malloc(nf * one + 1);
            if (l->thumbs) {
                memcpy(l->thumbs, out, nf * one);
                for (size_t p = 0; p < nf * THUMB_W * THUMB_H; p++)
                    l->thumbs[p] |= 0xff000000u;
            }
            l->n = (int) nf;
            l->state = l->thumbs ? 1 : 2;
        }
    }
    if (CHANGED)
        CHANGED(CHANGED_DATA);
}

static Look *look(SxApp *app, const char *path, int kind, int nth)
{
    for (int i = 0; i < N_LOOKS; i++)
        if (LOOKS[i].kind == kind && LOOKS[i].nth == nth && !strcmp(LOOKS[i].path, path))
            return &LOOKS[i];
    if (N_LOOKS == CAP_LOOKS) {
        int cap = CAP_LOOKS ? CAP_LOOKS * 2 : 32;
        Look *n = realloc(LOOKS, sizeof *n * (size_t) cap);
        if (!n)
            return NULL;
        LOOKS = n, CAP_LOOKS = cap;
    }
    Look *l = &LOOKS[N_LOOKS];
    memset(l, 0, sizeof *l);
    snprintf(l->path, sizeof l->path, "%s", path);
    l->kind = kind, l->nth = nth;
    char map[32], vf[200];
    snprintf(map, sizeof map, "0:%c:%d", kind == ROW_AUDIO ? 'a' : 'v', nth);
    snprintf(vf, sizeof vf, "fps=1/%g,scale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:(ow-iw)/2:(oh-ih)/2",
             THUMB_EVERY, THUMB_W, THUMB_H, THUMB_W, THUMB_H);
    /* a sound that starts later in its file (its own ffmpeg took longer to open): silence before
     * it, so the waveform sits where it plays */
    const char *aud[] = { "ffmpeg", "-nostdin", "-v", "error", "-i", path, "-map", map, "-af",
                          "aresample=async=1:first_pts=0", "-ac", "1", "-ar", "4000", "-f", "s16le", "-", NULL };
    const char *vid[] = { "ffmpeg", "-nostdin", "-v", "error", "-skip_frame", "nokey", "-i", path, "-map", map,
                          "-vf", vf, "-f", "rawvideo", "-pix_fmt", "bgra", "-", NULL };
    job(app, kind == ROW_AUDIO ? aud : vid, looked, (void *) LOOK_TAG(N_LOOKS));
    return &LOOKS[N_LOOKS++];
}

const unsigned char *media_peaks(SxApp *app, const char *path, int nth, int *n)
{
    Look *l = look(app, path, ROW_AUDIO, nth);
    if (!l || l->state != 1)
        return NULL;
    *n = l->n;
    return l->peaks;
}

const uint32_t *media_thumbs(SxApp *app, const char *path, int nth, int *n)
{
    Look *l = look(app, path, ROW_VIDEO, nth);
    if (!l || l->state != 1)
        return NULL;
    *n = l->n;
    return l->thumbs;
}

void media_forget(void)
{
    for (int i = 0; i < N_LOOKS; i++)
        free(LOOKS[i].peaks), free(LOOKS[i].thumbs);
    N_LOOKS = 0;
    N_KNOWN = 0;
    GEN++;                              /* jobs still running: theirs is the old one now */
}
