/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* ffmpeg does slynxmedia's recording: the screen through x11grab (X11 only), the camera, the sound
 * through PipeWire's / PulseAudio's pulse input; each its own track, nothing mixed, so the editor
 * can turn each up or down, switch it off, cut it, put the camera where it likes: an MKV with
 * video "Screen", video "Camera", sound "Screen sound", sound "Microphone" (a crash never loses
 * what was recorded so far). Sound only: FLAC, two sources an MKA of two FLAC tracks. The window's
 * corner and size for the camera go along as a tag (slynxmedia_camera), the editor's start.
 *
 * The video encoder is found once, at start, with a short test picture: the graphics chip's own
 * (VAAPI on AMD and Intel, NVENC on NVIDIA), so a game and the processor don't suffer; else one
 * that works in software (libx264, VP9, MPEG-4 as the last). A keyframe every second, so a fast cut
 * later lands at most a second off.
 *
 * Each source has an ffmpeg of its own (see "one part" below), joined into one file at the end.
 *
 * Pause: ffmpeg can't, so a pause ends a part and going on starts the next one; Stop joins the
 * parts without re-encoding (the concat demuxer) and deletes them. */
#define _GNU_SOURCE
#include "media.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static SxApp *APP;
static char VENC[64], VDEV[128], AENC[32], AV1[32];
static int MP3;                         /* libmp3lame is there (export) */
static int PROBED;

/* ---- which encoders work here ---- */
typedef struct {
    void (*done)(void *data);
    void *data;
} Probe;

static void probed(SxApp *app, int code, const char *out, void *data)
{
    (void) app, (void) code;
    Probe *p = data;
    char line[256];
    const char *pos = out ? out : "";
    *VENC = *VDEV = *AENC = *AV1 = 0;
    MP3 = 0;
    while (sx_next_line(&pos, line, sizeof line)) {
        if (!strncmp(line, "video ", 6))
            sscanf(line + 6, "%63s %127s", VENC, VDEV);
        else if (!strncmp(line, "audio ", 6))
            sscanf(line + 6, "%31s", AENC);
        else if (!strncmp(line, "av1 ", 4))
            sscanf(line + 4, "%31s", AV1);
        else if (!strcmp(line, "mp3 yes"))
            MP3 = 1;
    }
    PROBED = 1;
    if (p->done)
        p->done(p->data);
    free(p);
}

void rec_probe(SxApp *app, void (*done)(void *data), void *data)
{
    APP = app;
    /* each tried on a fraction of a second of a test picture (or silence); the first that works */
    static const char script[] =
        "t() { ffmpeg -nostdin -hide_banner -loglevel error \"$@\" -f null - >/dev/null 2>&1; }\n"
        "P='-f lavfi -i testsrc=s=320x240:d=0.2:r=30'\n"
        "V=\n"
        "for d in /dev/dri/renderD*; do\n"
        "  [ -e \"$d\" ] || continue\n"
        "  if t -init_hw_device vaapi=va:$d -filter_hw_device va $P -vf format=nv12,hwupload -c:v h264_vaapi -qp 23;"
        " then V=\"h264_vaapi $d\"; break; fi\n"
        "done\n"
        "[ -z \"$V\" ] && t $P -c:v h264_nvenc && V=h264_nvenc\n"
        "for e in libx264 libvpx-vp9 mpeg4; do\n"
        "  [ -n \"$V\" ] && break\n"
        "  t $P -pix_fmt yuv420p -c:v $e && V=$e\n"
        "done\n"
        "A=\n"
        "for e in libopus libvorbis flac; do\n"
        "  t -f lavfi -i anullsrc=r=48000:cl=stereo -t 0.2 -c:a $e && { A=$e; break; }\n"
        "done\n"
        /* for the export: AV1 by the graphics chip (WebM), MP3 */
        "AV=\n"
        "case \"$V\" in h264_vaapi*) D=${V#h264_vaapi }; t -init_hw_device vaapi=va:$D -filter_hw_device va $P"
        " -vf format=nv12,hwupload -c:v av1_vaapi && AV=av1_vaapi ;; h264_nvenc) t $P -c:v av1_nvenc && AV=av1_nvenc ;; esac\n"
        "M=no; t -f lavfi -i anullsrc=r=48000:cl=stereo -t 0.2 -c:a libmp3lame && M=yes\n"
        "echo \"video $V\"; echo \"audio $A\"; echo \"av1 $AV\"; echo \"mp3 $M\"\n";
    Probe *p = calloc(1, sizeof *p);
    if (!p)
        return;
    p->done = done, p->data = data;
    char *argv[] = { "sh", "-c", (char *) script, NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, probed, p) < 0) {
        PROBED = 1;
        free(p);
        if (done)
            done(data);
    }
}

const char *rec_video_encoder(void)
{
    return VENC;
}

const char *rec_av1_encoder(void)
{
    return AV1;
}

int rec_has_mp3(void)
{
    return MP3;
}

const char *rec_video_device(void)
{
    return VDEV;
}

/* the video encoder's options (after -c:v), as a recording uses them; how many (≤ 12) */
int rec_video_options(const char **o)
{
    int n = 0;
    if (!strcmp(VENC, "h264_vaapi")) {
        o[n++] = "-qp", o[n++] = "23";
    } else if (!strcmp(VENC, "h264_nvenc")) {
        o[n++] = "-preset", o[n++] = "p4", o[n++] = "-rc", o[n++] = "vbr", o[n++] = "-cq", o[n++] = "23";
        o[n++] = "-b:v", o[n++] = "0";
    } else if (!strcmp(VENC, "libx264")) {
        o[n++] = "-preset", o[n++] = "veryfast", o[n++] = "-crf", o[n++] = "23";
    } else if (!strcmp(VENC, "libvpx-vp9")) {
        o[n++] = "-deadline", o[n++] = "realtime", o[n++] = "-cpu-used", o[n++] = "8", o[n++] = "-row-mt";
        o[n++] = "1", o[n++] = "-crf", o[n++] = "32", o[n++] = "-b:v", o[n++] = "0";
    } else {
        o[n++] = "-q:v", o[n++] = "3";
    }
    return n;
}

const char *rec_audio_encoder(void)
{
    return *AENC ? AENC : "flac";
}

/* ---- one part: an ffmpeg for each source ----
 * Never all in one ffmpeg: since ffmpeg 7 it keeps its inputs level with each other, and a screen
 * grabber held back for the sound loses those frames (4 a second instead of 30). So each source
 * its own, with the clock's time on what it records (-copyts), into a file of its own; at the end
 * they're put side by side by those times into the one file (no re-encoding). A crash leaves them
 * as they are, each a good file, in the project. */
enum { K_SCREEN, K_CAMERA, K_SOUND };
enum { MAX_PROCS = 2 + N_SRC };

typedef struct {
    pid_t pid;
    int err_fd, status, gone;
    char err[1024];
    size_t errn;
    int kind, src;                      /* K_*; the sound's SRC_* */
    char tag[16];                       /* in the replay buffer's piece names */
    char title[160];                    /* the track's name */
    char file[4200];                    /* a part: its own file (the replay buffer: "") */
} Proc;

static Proc PR[MAX_PROCS];
static int NPR, STOPPED, KILL_TIMER = -1, MERGING, SEGMODE;
static char OUT_FILE[4096], CAM_TAG[64], FAIL_WHY[700];
static void (*ENDED)(int ok, const char *why, void *data);
static void *ENDED_DATA;

int rec_running(void)
{
    if (MERGING)
        return 1;
    for (int i = 0; i < NPR; i++)
        if (PR[i].pid > 0)
            return 1;
    return 0;
}

typedef struct {
    char *v[96];
    int n;
    char store[8192];
    size_t used;
} Args;

static void arg(Args *a, const char *s)
{
    size_t l = strlen(s) + 1;
    if (a->n >= 95 || a->used + l > sizeof a->store)
        return;
    char *d = a->store + a->used;
    memcpy(d, s, l);
    a->used += l;
    a->v[a->n++] = d;
    a->v[a->n] = NULL;
}

static void argf(Args *a, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void argf(Args *a, const char *fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    arg(a, b);
}

/* what ffmpeg said last: why it failed */
static void last_words(const Proc *p, char *why, size_t n)
{
    char buf[sizeof p->err];
    memcpy(buf, p->err, p->errn);
    buf[p->errn] = 0;
    char *end = buf + p->errn;
    while (end > buf && (end[-1] == '\n' || end[-1] == '\r'))
        *--end = 0;
    char *last = strrchr(buf, '\n');
    if (WIFEXITED(p->status) && WEXITSTATUS(p->status) == 127 && !p->errn)
        snprintf(why, n, "%s", _("ffmpeg isn't installed."));
    else if (*buf)
        snprintf(why, n, "ffmpeg (%s): %.500s", p->title, last ? last + 1 : buf);
    else
        snprintf(why, n, "%s", _("ffmpeg stopped."));
}

static void force(SxApp *app, void *data)
{
    (void) app, (void) data;
    KILL_TIMER = -1;
    for (int i = 0; i < NPR; i++)
        if (PR[i].pid > 0)
            kill(PR[i].pid, SIGKILL);   /* it didn't finish in 8 seconds: its stderr closes, then gone */
}

static void stop_all(void)
{
    for (int i = 0; i < NPR; i++)
        if (PR[i].pid > 0)
            kill(PR[i].pid, SIGINT);    /* as q or Ctrl+C: it writes what's left and closes the file */
    if (KILL_TIMER < 0)
        KILL_TIMER = sx_after(APP, 8000, force, NULL);
}

/* ---- the sources side by side into one file ---- */
typedef struct {
    int n;
    char **files[MAX_PROCS];            /* each source's files in order (the replay buffer: pieces) */
    int nf[MAX_PROCS];
    double *at[MAX_PROCS], *len[MAX_PROCS]; /* each file's start (the clock's time; ≤ 0 unknown), length */
    int known;                          /* those known (the replay buffer's lists); else the first asked */
    char title[MAX_PROCS][160];
    char list[MAX_PROCS][4300];         /* the concat list where it's several files */
    char out[4200], cam_tag[64];
    int del;                            /* the files deleted once joined (never the replay buffer's) */
    int sync;                           /* waited for (the program ends) */
    void (*done)(int ok, const char *why, void *data);
    void *data;
} Merge;

static void merge_free(Merge *m)
{
    for (int i = 0; i < m->n; i++) {
        if (*m->list[i])
            unlink(m->list[i]);
        for (int k = 0; k < m->nf[i]; k++)
            free(m->files[i][k]);
        free(m->files[i]);
        free(m->at[i]);
        free(m->len[i]);
    }
    free(m);
}

static void merged(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Merge *m = data;
    char why[600] = "";
    if (code == 0 && m->del) {
        for (int i = 0; i < m->n; i++)
            for (int k = 0; k < m->nf[i]; k++)
                unlink(m->files[i][k]);
    } else if (code != 0) {
        snprintf(why, sizeof why, "%.*s", (int) strcspn(out ? out : "", "\n"),
                 out && *out ? out : _("ffmpeg stopped."));     /* not joined: each stays as it is */
    }
    void (*done)(int, const char *, void *) = m->done;
    void *dd = m->data;
    merge_free(m);
    if (done)
        done(code == 0, why, dd);
}

/* the start times known: ffmpeg puts each source at its place */
static void merge_probed(SxApp *app, int code, const char *out, void *data)
{
    (void) code;
    Merge *m = data;
    double st[MAX_PROCS], ref = 0;
    const char *pos = out ? out : "";
    char line[128];
    for (int i = 0; i < m->n; i++) {
        if (!m->known)                  /* each source's first file, one line each */
            m->at[i][0] = sx_next_line(&pos, line, sizeof line) ? strtod(line, NULL) : -1;
        st[i] = m->at[i][0];
        if (st[i] > ref)
            ref = st[i];
    }
    /* a source without a time, or one far off (another clock): from the start */
    double min = ref;
    for (int i = 0; i < m->n; i++) {
        if (st[i] <= 0 || ref - st[i] > 600)
            st[i] = -1;
        else if (st[i] < min)
            min = st[i];
    }
    Args a = { .n = 0 };
    arg(&a, "ffmpeg");
    arg(&a, "-nostdin");
    arg(&a, "-hide_banner");
    arg(&a, "-loglevel");
    arg(&a, "error");
    arg(&a, "-y");
    for (int i = 0; i < m->n; i++) {
        arg(&a, "-itsoffset");
        argf(&a, "%.6f", st[i] >= 0 ? st[i] - min : 0.0);
        if (m->nf[i] > 1) {
            snprintf(m->list[i], sizeof m->list[i], "%s.%d.txt", m->out, i);
            FILE *f = fopen(m->list[i], "we");
            if (!f) {
                merged(app, 1, strerror(errno), m);
                return;
            }
            for (int k = 0; k < m->nf[i]; k++) {
                fputs("file '", f);     /* ' inside a name: '\'' */
                for (const char *s = m->files[i][k]; *s; s++)
                    if (*s == '\'')
                        fputs("'\\''", f);
                    else
                        fputc(*s, f);
                fputs("'\n", f);
                /* how long it is (a piece with the clock's times says its end, from 1970, as its
                 * length: concat would put the next one decades later) */
                if (m->len[i][k] > 0 && m->len[i][k] < 600)
                    fprintf(f, "duration %.6f\n", m->len[i][k]);
            }
            fclose(f);
            arg(&a, "-f");
            arg(&a, "concat");
            arg(&a, "-safe");
            arg(&a, "0");
            arg(&a, "-i");
            arg(&a, m->list[i]);
        } else {
            arg(&a, "-i");
            arg(&a, m->files[i][0]);
        }
    }
    for (int i = 0; i < m->n; i++) {
        arg(&a, "-map");
        argf(&a, "%d", i);
    }
    arg(&a, "-map_metadata");
    arg(&a, "-1");
    for (int i = 0; i < m->n; i++) {
        argf(&a, "-metadata:s:%d", i);
        argf(&a, "title=%s", m->title[i]);
    }
    if (*m->cam_tag) {                  /* where the window put the camera: the editor starts there */
        arg(&a, "-metadata");
        argf(&a, "slynxmedia_camera=%s", m->cam_tag);
    }
    arg(&a, "-c");
    arg(&a, "copy");
    arg(&a, m->out);
    if (getenv("SLYNXMEDIA_DEBUG")) {
        for (int i = 0; a.v[i]; i++)
            fprintf(stderr, "%s%s", i ? " " : "", a.v[i]);
        fputc('\n', stderr);
    }
    if (m->sync) {
        char *o = NULL;
        int c = sx_run(a.v, NULL, NULL, SX_RUN_STDERR, &o);
        merged(app, c, o, m);
        sx_run_free(o);
    } else if (sx_run_async(app, a.v, NULL, NULL, SX_RUN_STDERR, merged, m) < 0) {
        merged(app, 1, _("ffmpeg didn't start."), m);
    }
}

/* each source's first file asked when it begins (the clock's time), unless known; then joined */
static void merge_start(SxApp *app, Merge *m)
{
    if (m->known) {
        merge_probed(app, 0, NULL, m);
        return;
    }
    Args a = { .n = 0 };
    arg(&a, "sh");
    arg(&a, "-c");
    arg(&a, "for f; do ffprobe -v error -show_entries format=start_time -of csv=p=0 \"$f\" | head -n 1 | "
            "grep . || echo -1; done");
    arg(&a, "sh");
    for (int i = 0; i < m->n; i++)
        arg(&a, m->files[i][0]);
    if (m->sync) {
        char *o = NULL;
        int c = sx_run(a.v, NULL, NULL, SX_RUN_QUIET, &o);
        merge_probed(app, c, o, m);
        sx_run_free(o);
    } else if (sx_run_async(app, a.v, NULL, NULL, SX_RUN_QUIET, merge_probed, m) < 0) {
        merge_probed(app, 1, "", m);
    }
}

static Merge *merge_new(const char *out, void (*done)(int ok, const char *why, void *data), void *data)
{
    Merge *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    snprintf(m->out, sizeof m->out, "%s", out);
    snprintf(m->cam_tag, sizeof m->cam_tag, "%s", CAM_TAG);
    m->done = done, m->data = data;
    return m;
}

static int merge_add(Merge *m, const char *title, char *const *files, int nf)
{
    if (m->n >= MAX_PROCS || nf <= 0)
        return 0;
    m->files[m->n] = calloc((size_t) nf, sizeof(char *));
    m->at[m->n] = calloc((size_t) nf, sizeof(double));
    m->len[m->n] = calloc((size_t) nf, sizeof(double));
    if (!m->files[m->n] || !m->at[m->n] || !m->len[m->n]) {
        free(m->files[m->n]), free(m->at[m->n]), free(m->len[m->n]);
        m->files[m->n] = NULL, m->at[m->n] = m->len[m->n] = NULL;
        return 0;
    }
    for (int k = 0; k < nf; k++)
        m->files[m->n][k] = strdup(files[k]);
    m->nf[m->n] = nf;
    snprintf(m->title[m->n], sizeof m->title[0], "%s", title);
    m->n++;
    return 1;
}

/* ---- all of a part's ffmpegs done ---- */
static void part_merged(int ok, const char *why, void *data)
{
    (void) data;
    MERGING = 0;
    if (ENDED)
        ENDED(ok, ok ? FAIL_WHY : why, ENDED_DATA);
}

static void all_gone(int sync)
{
    if (KILL_TIMER >= 0)
        sx_after_cancel(APP, KILL_TIMER), KILL_TIMER = -1;
    if (SEGMODE) {                      /* the replay buffer: its pieces stay where they are */
        if (!sync && ENDED)
            ENDED(STOPPED && !*FAIL_WHY, FAIL_WHY, ENDED_DATA);
        return;
    }
    Merge *m = merge_new(OUT_FILE, sync ? NULL : part_merged, NULL);
    if (!m) {
        if (!sync && ENDED)
            ENDED(0, strerror(ENOMEM), ENDED_DATA);
        return;
    }
    m->del = 1, m->sync = sync;
    for (int i = 0; i < NPR; i++) {
        struct stat sb;
        if (stat(PR[i].file, &sb) == 0 && sb.st_size > 0) {
            char *f = PR[i].file;
            merge_add(m, PR[i].title, &f, 1);
        } else {
            unlink(PR[i].file);         /* an empty one */
        }
    }
    if (!m->n) {
        merge_free(m);
        if (!sync && ENDED)
            ENDED(0, *FAIL_WHY ? FAIL_WHY : _("ffmpeg stopped."), ENDED_DATA);
        return;
    }
    MERGING = !sync;
    merge_start(APP, m);
}

static void proc_gone(Proc *p)
{
    if (p->err_fd >= 0) {
        sx_unwatch(APP, p->err_fd);
        close(p->err_fd);
        p->err_fd = -1;
    }
    if (p->pid > 0)
        while (waitpid(p->pid, &p->status, 0) < 0 && errno == EINTR)
            ;
    p->pid = 0, p->gone = 1;
    int clean = WIFEXITED(p->status) && WEXITSTATUS(p->status) == 0;
    if (!STOPPED) {                     /* it ended by itself: the others stop too */
        if (!clean)
            last_words(p, FAIL_WHY, sizeof FAIL_WHY);
        else
            snprintf(FAIL_WHY, sizeof FAIL_WHY, "%s", _("ffmpeg ended by itself"));
        STOPPED = 1;
        stop_all();
    }
    for (int i = 0; i < NPR; i++)
        if (!PR[i].gone)
            return;
    all_gone(0);
}

static void from_ffmpeg(SxApp *app, void *data)
{
    (void) app;
    Proc *p = data;
    char buf[512];
    ssize_t k = read(p->err_fd, buf, sizeof buf);
    if (k <= 0) {                       /* its stderr closed: it's gone */
        proc_gone(p);
        return;
    }
    /* keep the newest kilobyte of what it said */
    if (p->errn + (size_t) k >= sizeof p->err) {
        size_t drop = p->errn + (size_t) k - (sizeof p->err - 1);
        if (drop > p->errn)
            drop = p->errn;
        memmove(p->err, p->err + drop, p->errn - drop);
        p->errn -= drop;
    }
    size_t take = (size_t) k < sizeof p->err - 1 - p->errn ? (size_t) k : sizeof p->err - 1 - p->errn;
    memcpy(p->err + p->errn, buf, take);
    p->errn += take;
}

static pid_t spawn(Args *a, int fd3, int *err_fd)
{
    int ep[2];
    if (pipe2(ep, O_CLOEXEC))
        return -1;
    pid_t p = fork();
    if (p == 0) {
        setpgid(0, 0);                  /* a Ctrl+C in a terminal that started us doesn't cut the file */
        prctl(PR_SET_PDEATHSIG, SIGINT); /* slynxmedia gone, however (a crash, kill -9): ffmpeg closes the file and ends */
        if (getppid() == 1)
            _exit(1);                   /* it went before that took */
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 1);
        dup2(ep[1], 2);
        if (fd3 >= 0) {                 /* the program's sound as fd 3 */
            dup2(fd3, 3);
            sx_close_from(4);
        } else {
            sx_close_from(3);
        }
        signal(SIGINT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        execvp("ffmpeg", a->v);
        _exit(127);
    }
    close(ep[1]);
    if (p < 0) {
        close(ep[0]);
        return -1;
    }
    *err_fd = ep[0];
    if (getenv("SLYNXMEDIA_DEBUG")) {   /* the command, for trying it out */
        for (int i = 0; a->v[i]; i++)
            fprintf(stderr, "%s%s", i ? " " : "", a->v[i]);
        fputc('\n', stderr);
    }
    return p;
}

/* one source's ffmpeg command: its input, its encoder, its own file (or the replay buffer's pieces) */
static void build(Args *a, const RecWhat *w, const Proc *p, int vaapi, int pipe_in)
{
    arg(a, "ffmpeg");
    arg(a, "-nostdin");
    arg(a, "-hide_banner");
    arg(a, "-loglevel");
    arg(a, "error");
    arg(a, "-y");
    int fps = 30;
    if (p->kind != K_SOUND && vaapi) {  /* the graphics chip, before the input */
        arg(a, "-init_hw_device");
        argf(a, "vaapi=va:%s", VDEV);
        arg(a, "-filter_hw_device");
        arg(a, "va");
    }
    if (p->kind == K_SCREEN) {
        const char *disp = getenv("DISPLAY");
        fps = w->fps > 0 ? w->fps : 30;
        arg(a, "-f");
        arg(a, "x11grab");
        arg(a, "-framerate");
        argf(a, "%d", fps);
        arg(a, "-video_size");
        argf(a, "%dx%d", w->w & ~1, w->h & ~1);     /* H.264 and friends want even sizes */
        arg(a, "-draw_mouse");
        arg(a, "1");
        arg(a, "-i");
        argf(a, "%s+%d,%d", disp && *disp ? disp : ":0", w->x, w->y);
    } else if (p->kind == K_CAMERA) {
        const char *ci[16];
        int n = cam_args(&w->camsel, ci);
        for (int i = 0; i < n; i++) {
            if (!strcmp(ci[i], "-i")) { /* the clock's time on each picture, as the screen's */
                if (w->camsel.fake) {
                    arg(a, "-use_wallclock_as_timestamps");
                    arg(a, "1");
                } else {
                    arg(a, "-ts");
                    arg(a, "abs");
                }
            }
            arg(a, ci[i]);
        }
    } else if (pipe_in) {               /* 48 kHz stereo floats, as meter.c writes them */
        arg(a, "-f");
        arg(a, "f32le");
        arg(a, "-ar");
        arg(a, "48000");
        arg(a, "-ac");
        arg(a, "2");
        arg(a, "-use_wallclock_as_timestamps");
        arg(a, "1");
        arg(a, "-i");
        arg(a, "pipe:3");
    } else {
        arg(a, "-f");
        arg(a, "pulse");
        arg(a, "-name");                /* how the sound server (and slynxbar) calls it */
        arg(a, "slynxmedia");
        arg(a, "-stream_name");
        arg(a, p->src == SRC_MIC ? _("Recording the microphone") : _("Recording the screen sound"));
        arg(a, "-i");
        arg(a, meter_device(p->src));
    }
    arg(a, "-copyts");                  /* the clock's time kept: the sources are put side by side by it */
    const char *fmt = vaapi ? "format=nv12,hwupload" : "format=yuv420p";
    if (p->kind == K_SCREEN) {
        arg(a, "-vf");
        arg(a, fmt);
    } else if (p->kind == K_CAMERA) {   /* as big as it is (even sizes for the encoder) */
        arg(a, "-vf");
        argf(a, "scale=trunc(iw/2)*2:trunc(ih/2)*2,%s", fmt);
    } else {                            /* at its recording level */
        arg(a, "-af");
        argf(a, "aresample=async=1,volume=%.2f", w->vol[p->src] / 100.0);
    }
    if (p->kind != K_SOUND) {
        arg(a, "-c:v");
        arg(a, VENC);
        const char *vo[12];
        int nvo = rec_video_options(vo);
        for (int i = 0; i < nvo; i++)
            arg(a, vo[i]);
        arg(a, "-g");                   /* a keyframe every second: a fast cut lands at most that far off */
        argf(a, "%d", fps);
    } else {
        int picture = (w->picture && w->w >= 2 && w->h >= 2) || w->cam;
        const char *ae = picture && *VENC ? rec_audio_encoder() : "flac";      /* sound only: FLAC */
        arg(a, "-c:a");
        arg(a, ae);
        if (!strcmp(ae, "libopus")) {
            arg(a, "-b:a");
            arg(a, "160k");
        } else if (!strcmp(ae, "libvorbis")) {
            arg(a, "-q:a");
            arg(a, "5");
        }
    }
    if (w->segdir) {                    /* the replay buffer: pieces of a few seconds, overwritten in a ring */
        arg(a, "-f");
        arg(a, "segment");
        arg(a, "-segment_time");
        argf(a, "%d", w->segsec);
        arg(a, "-segment_wrap");
        argf(a, "%d", w->segwrap);
        arg(a, "-segment_list");        /* the finished pieces with their times (rec_replay_save) */
        argf(a, "%s/piece-%s.csv", w->segdir, p->tag);
        arg(a, "-segment_list_type");
        arg(a, "csv");
        arg(a, "-segment_list_size");
        argf(a, "%d", w->segwrap);
        arg(a, "-segment_format");
        arg(a, "matroska");
        argf(a, "%s/piece-%s-%%03d.mkv", w->segdir, p->tag);
    } else {
        arg(a, p->file);
    }
}

int rec_start(SxApp *app, const RecWhat *w, const char *file, void (*ended)(int ok, const char *why, void *data),
              void *data)
{
    APP = app;
    if (rec_running())
        return 0;
    int vaapi = !strcmp(VENC, "h264_vaapi") && *VDEV;
    int screen = w->picture && *VENC && w->w >= 2 && w->h >= 2;
    int cam = w->cam && *VENC;
    int pipe_in = w->screen_sound && w->prog_fd >= 0;   /* one program's sound, from meter.c */
    memset(PR, 0, sizeof PR);
    NPR = 0;
    /* the sources, in this order: the editor's rows */
    if (screen)
        PR[NPR++] = (Proc) { .kind = K_SCREEN, .tag = "screen", .title = "Screen" };
    if (cam)
        PR[NPR++] = (Proc) { .kind = K_CAMERA, .tag = "camera", .title = "Camera" };
    if (pipe_in || (w->screen_sound && *meter_device(SRC_SCREEN))) {
        Proc s = { .kind = K_SOUND, .src = SRC_SCREEN, .tag = "sound" };
        if (pipe_in && *meter_program_chosen())
            snprintf(s.title, sizeof s.title, "Screen sound: %.140s", meter_program_chosen());
        else
            snprintf(s.title, sizeof s.title, "Screen sound");
        PR[NPR++] = s;
    }
    if (w->mic && *meter_device(SRC_MIC))
        PR[NPR++] = (Proc) { .kind = K_SOUND, .src = SRC_MIC, .tag = "mic", .title = "Microphone" };
    if (!NPR)
        return 0;
    *CAM_TAG = 0;
    if (screen && cam) {
        static const char *const C[] = { "top-left", "top-right", "bottom-left", "bottom-right" };
        snprintf(CAM_TAG, sizeof CAM_TAG, "%s %d%%", C[w->corner >= 0 && w->corner < 4 ? w->corner : 3],
                 w->cam_pct > 0 ? w->cam_pct : 25);
    }
    SEGMODE = w->segdir != NULL;
    snprintf(OUT_FILE, sizeof OUT_FILE, "%s", SEGMODE ? "" : file);
    /* a part: each source into "Recording 1 (part 1) (screen).mkv" next to it till joined */
    char stem[4096];
    snprintf(stem, sizeof stem, "%s", OUT_FILE);
    char *dot = strrchr(stem, '.'), *slash = strrchr(stem, '/');
    if (dot && (!slash || dot > slash))
        *dot = 0;
    for (int i = 0; i < NPR && !SEGMODE; i++) {
        char tag[sizeof PR[i].tag];
        snprintf(tag, sizeof tag, "%s", PR[i].tag);
        snprintf(PR[i].file, sizeof PR[i].file, "%.4000s (%s).%s", stem, tag, PR[i].kind == K_SOUND ? "mka" : "mkv");
    }
    for (int i = 0; i < NPR && SEGMODE; i++) {  /* the last run's list away: its pieces are */
        char lp[4400];
        snprintf(lp, sizeof lp, "%s/piece-%s.csv", w->segdir, PR[i].tag);
        unlink(lp);
    }
    STOPPED = 0, MERGING = 0, *FAIL_WHY = 0;
    ENDED = ended, ENDED_DATA = data;
    for (int i = 0; i < NPR; i++) {
        Args a = { .n = 0 };
        int fromprog = PR[i].kind == K_SOUND && PR[i].src == SRC_SCREEN && pipe_in;
        build(&a, w, &PR[i], vaapi, fromprog);
        PR[i].err_fd = -1;
        PR[i].pid = spawn(&a, fromprog ? w->prog_fd : -1, &PR[i].err_fd);
        if (PR[i].pid <= 0) {           /* the ones already going stop again; nothing kept */
            PR[i].pid = 0;
            ENDED = NULL;
            NPR = i;
            rec_abort();
            for (int k = 0; k < i; k++)
                if (*PR[k].file)
                    unlink(PR[k].file);
            NPR = 0;
            return 0;
        }
        sx_watch(app, PR[i].err_fd, from_ffmpeg, &PR[i]);
    }
    return 1;
}

void rec_stop(void)
{
    if (STOPPED || !rec_running() || MERGING)
        return;
    STOPPED = 1;
    stop_all();
}

void rec_abort(void)
{
    int any = 0;
    for (int i = 0; i < NPR; i++)
        if (PR[i].pid > 0)
            kill(PR[i].pid, SIGINT), any = 1;    /* the program ends: the files closed properly, 8 s at most */
    if (!any)
        return;
    STOPPED = 1;
    for (int t = 0; t < 160; t++) {
        int left = 0;
        for (int i = 0; i < NPR; i++)
            if (PR[i].pid > 0) {
                if (waitpid(PR[i].pid, NULL, WNOHANG) == PR[i].pid)
                    PR[i].pid = 0;
                else
                    left = 1;
            }
        if (!left)
            break;
        usleep(50000);
    }
    for (int i = 0; i < NPR; i++) {
        if (PR[i].pid > 0) {
            kill(PR[i].pid, SIGKILL);
            waitpid(PR[i].pid, NULL, 0);
        }
        PR[i].pid = 0, PR[i].gone = 1;
        if (PR[i].err_fd >= 0) {
            sx_unwatch(APP, PR[i].err_fd);
            close(PR[i].err_fd);
            PR[i].err_fd = -1;
        }
    }
    if (ENDED)
        all_gone(1);                    /* a part: still joined, waited for */
}

/* ---- the replay buffer's last seconds ----
 * Each source's segment muxer keeps a list of its finished pieces: name, start, end (the clock's
 * times); the newest, still being written, isn't in it yet. */
int rec_replay_save(SxApp *app, const char *segdir, int seconds, const char *out,
                    void (*done)(int ok, const char *why, void *data), void *data)
{
    APP = app;
    if (!SEGMODE || !NPR)
        return 0;
    Merge *m = merge_new(out, done, data);
    if (!m)
        return 0;
    m->known = 1;
    /* pieces of 2 s (a keyframe each second: about that), as many as the seconds ask, and one */
    int want = seconds / 2 + 1;
    for (int i = 0; i < NPR; i++) {
        char lp[4400], line[600];
        snprintf(lp, sizeof lp, "%s/piece-%s.csv", segdir, PR[i].tag);
        FILE *f = fopen(lp, "re");
        if (!f)
            continue;
        enum { MAXP = 400 };
        static char names[MAXP][4400];
        static double t0[MAXP], t1[MAXP];
        int n = 0;
        while (fgets(line, sizeof line, f)) {
            char *c2 = strrchr(line, ','), *c1;
            if (!c2)
                continue;
            *c2 = 0;
            if (!(c1 = strrchr(line, ',')))
                continue;
            *c1 = 0;
            if (n == MAXP) {            /* the oldest out */
                memmove(names, names + 1, sizeof names[0] * (MAXP - 1));
                memmove(t0, t0 + 1, sizeof t0[0] * (MAXP - 1));
                memmove(t1, t1 + 1, sizeof t1[0] * (MAXP - 1));
                n--;
            }
            snprintf(names[n], sizeof names[0], "%s/%s", segdir, line);
            t0[n] = strtod(c1 + 1, NULL), t1[n] = strtod(c2 + 1, NULL);
            n++;
        }
        fclose(f);
        int from = n > want ? n - want : 0;
        while (from < n - 1 && t0[from] <= 0)   /* the very first piece's start isn't known */
            from++;
        char *files[MAXP];
        int nf = 0;
        for (int k = from; k < n; k++)
            if (access(names[k], R_OK) == 0)
                files[nf++] = names[k];
        if (!nf || !merge_add(m, PR[i].title, files, nf))
            continue;
        for (int k = from, j = 0; k < n && j < nf; k++)
            if (files[j] == names[k]) {
                m->at[m->n - 1][j] = t0[k];
                /* till the next starts, where it follows on; else its own end */
                double e = k + 1 < n && t0[k + 1] > t0[k] && t0[k + 1] - t1[k] < 0.1 ? t0[k + 1] : t1[k];
                m->len[m->n - 1][j] = t0[k] > 0 ? e - t0[k] : 0;
                j++;
            }
    }
    if (!m->n) {
        merge_free(m);
        return -1;
    }
    merge_start(app, m);
    return 1;
}

/* ---- the parts into one ---- */
typedef struct {
    char **parts;
    int n, keep;
    char list[4200];
    void (*done)(int ok, const char *why, void *data);
    void *data;
} Join;

static void joined(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Join *j = data;
    if (code == 0 && !j->keep)
        for (int i = 0; i < j->n; i++)
            unlink(j->parts[i]);
    unlink(j->list);
    char why[600] = "";
    if (code != 0)
        snprintf(why, sizeof why, "%.*s", (int) strcspn(out ? out : "", "\n"), out && *out ? out : _("ffmpeg stopped."));
    if (j->done)
        j->done(code == 0, why, j->data);
    for (int i = 0; i < j->n; i++)
        free(j->parts[i]);
    free(j->parts);
    free(j);
}

int rec_join(SxApp *app, char *const *parts, int n, const char *out, int keep,
             void (*done)(int ok, const char *why, void *data), void *data)
{
    if (n <= 0)
        return 0;
    if (n == 1 && !keep) {
        int ok = rename(parts[0], out) == 0;
        if (done)
            done(ok, ok ? "" : strerror(errno), data);
        return ok;
    }
    Join *j = calloc(1, sizeof *j);
    if (!j)
        return 0;
    j->parts = calloc((size_t) n, sizeof *j->parts);
    j->n = n, j->keep = keep, j->done = done, j->data = data;
    snprintf(j->list, sizeof j->list, "%s.parts.txt", out);
    FILE *f = fopen(j->list, "we");
    if (!f || !j->parts) {
        if (f)
            fclose(f);
        free(j->parts);
        free(j);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        j->parts[i] = strdup(parts[i]);
        fputs("file '", f);             /* ' inside a name: '\'' */
        for (const char *s = parts[i]; *s; s++)
            if (*s == '\'')
                fputs("'\\''", f);
            else
                fputc(*s, f);
        fputs("'\n", f);
    }
    fclose(f);
    /* every track (-map 0); the tags (the camera's place) from the first part: concat drops them */
    char *argv[] = { "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0",
                     "-i", j->list, "-i", j->parts[0], "-map", "0", "-map_metadata", "1", "-c", "copy", (char *) out,
                     NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_STDERR, joined, j) < 0) {
        unlink(j->list);
        for (int i = 0; i < n; i++)
            free(j->parts[i]);
        free(j->parts);
        free(j);
        return 0;
    }
    return 1;
}
