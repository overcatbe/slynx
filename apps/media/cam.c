/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia's camera: which there are (sysfs, nothing opened), how to read one (ffmpeg asked once
 * for its formats, nothing streamed: MJPEG up to 1280 × 720 where it has it, else raw up to
 * 640 × 480, so the USB doesn't choke), and a small live picture of it for the preview (ffmpeg,
 * 10 frames a second, raw BGRA through a pipe). The camera is only read while Camera is ticked.
 *
 * SLYNXMEDIA_TEST_CAMERA=1: one camera, a test picture (ffmpeg's testsrc2, 640 × 480), for trying
 * slynxmedia out without a camera (or without switching a real one on). */
#define _GNU_SOURCE
#include "media.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static int fake(void)
{
    const char *t = getenv("SLYNXMEDIA_TEST_CAMERA");
    return t && *t && strcmp(t, "0");
}

static int by_number(const void *a, const void *b)
{
    return atoi(((const CamDev *) a)->dev + 10) - atoi(((const CamDev *) b)->dev + 10);   /* /dev/video */
}

int cam_list(CamDev *out, int max)
{
    if (fake()) {
        snprintf(out[0].dev, sizeof out[0].dev, "test");
        snprintf(out[0].name, sizeof out[0].name, "%s", _("Test picture"));
        return 1;
    }
    int n = 0;
    DIR *d = opendir("/sys/class/video4linux");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < max) {
        if (strncmp(e->d_name, "video", 5))
            continue;
        char p[300], idx[16] = "", name[128] = "";
        snprintf(p, sizeof p, "/sys/class/video4linux/%s/index", e->d_name);
        FILE *f = fopen(p, "re");
        if (f) {
            if (!fgets(idx, sizeof idx, f))
                *idx = 0;
            fclose(f);
        }
        if (atoi(idx) != 0)             /* a camera's second node: its metadata, not pictures */
            continue;
        snprintf(p, sizeof p, "/sys/class/video4linux/%s/name", e->d_name);
        f = fopen(p, "re");
        if (f) {
            if (!fgets(name, sizeof name, f))
                *name = 0;
            fclose(f);
        }
        name[strcspn(name, "\n")] = 0;
        /* "ASUS FHD webcam: ASUS IR camera": the part after the colon, unless it's just the first
         * part cut short ("ASUS FHD webcam: ASUS FHD webca") */
        char *colon = strstr(name, ": "), *show = name;
        if (colon) {
            *colon = 0;
            if (strncmp(name, colon + 2, strlen(colon + 2)))
                show = colon + 2;
        }
        snprintf(out[n].dev, sizeof out[n].dev, "/dev/%.50s", e->d_name);
        snprintf(out[n].name, sizeof out[n].name, "%.90s", *show ? show : e->d_name);
        n++;
    }
    if (d)
        closedir(d);
    qsort(out, (size_t) n, sizeof *out, by_number);
    return n;
}

/* ---- how to read it ---- */
typedef struct {
    CamSel sel;
    void (*done)(const CamSel *sel, void *data);
    void *data;
} Probe;

/* the biggest size in a list ("1920x1080 1280x720 640x480") within mw × mh */
static int best_size(const char *list, int mw, int mh, int *bw, int *bh)
{
    int found = 0;
    *bw = *bh = 0;
    for (const char *s = list; *s;) {
        int w, h, len;
        if (sscanf(s, "%dx%d%n", &w, &h, &len) == 2) {
            if (w <= mw && h <= mh && w * h > *bw * *bh)
                *bw = w, *bh = h, found = 1;
            s += len;
        } else {
            s++;
        }
    }
    return found;
}

static void probed(SxApp *app, int code, const char *out, void *data)
{
    (void) app, (void) code;
    Probe *p = data;
    const char *pos = out ? out : "";
    char line[1024];
    int mj = 0, mw = 0, mh = 0, rw = 0, rh = 0, raw = 0;
    while (sx_next_line(&pos, line, sizeof line)) {
        /* [video4linux2,v4l2 @ …] Compressed:       mjpeg :          Motion-JPEG : 1280x720 640x480 */
        char *c = strstr(line, "Compressed:"), *r = strstr(line, "Raw");
        char *sizes = strrchr(line, ':');
        if (!sizes)
            continue;
        if (c && strstr(c, "mjpeg"))
            mj = best_size(sizes + 1, 1280, 720, &mw, &mh);
        else if (r && strstr(r, "yuyv422"))
            raw = best_size(sizes + 1, 640, 480, &rw, &rh);
    }
    if (mj) {
        snprintf(p->sel.fmt, sizeof p->sel.fmt, "mjpeg");
        p->sel.w = mw, p->sel.h = mh;
    } else if (raw) {
        snprintf(p->sel.fmt, sizeof p->sel.fmt, "yuyv422");
        p->sel.w = rw, p->sel.h = rh;
    }                                   /* else: the camera's own choice, size unknown */
    if (p->done)
        p->done(&p->sel, p->data);
    free(p);
}

void cam_probe(SxApp *app, const char *dev, void (*done)(const CamSel *sel, void *data), void *data)
{
    Probe *p = calloc(1, sizeof *p);
    if (!p)
        return;
    p->done = done, p->data = data;
    snprintf(p->sel.dev, sizeof p->sel.dev, "%s", dev);
    if (fake() || !strcmp(dev, "test")) {
        p->sel.fake = 1;
        p->sel.w = 640, p->sel.h = 480;
        probed(app, 0, "", p);
        return;
    }
    char *argv[] = { "ffmpeg", "-hide_banner", "-nostdin", "-f", "v4l2", "-list_formats", "all", "-i", (char *) dev,
                     NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_STDERR, probed, p) < 0)
        probed(app, 1, "", p);
}

int cam_args(const CamSel *c, const char **out)
{
    static char size[32];
    int n = 0;
    if (c->fake) {
        out[n++] = "-re";
        out[n++] = "-f";
        out[n++] = "lavfi";
        out[n++] = "-i";
        out[n++] = "testsrc2=size=640x480:rate=30";
        return n;
    }
    out[n++] = "-f";
    out[n++] = "v4l2";
    if (*c->fmt) {
        out[n++] = "-input_format";
        out[n++] = c->fmt;
    }
    if (c->w > 0 && c->h > 0) {
        snprintf(size, sizeof size, "%dx%d", c->w, c->h);
        out[n++] = "-video_size";
        out[n++] = size;
    }
    out[n++] = "-framerate";
    out[n++] = "30";
    out[n++] = "-i";
    out[n++] = c->dev;
    return n;
}

/* ---- the live picture for the preview ---- */
static SxApp *APP;
static pid_t FEED;
static int FEED_FD = -1, FW, FH;
static uint32_t *BUF;
static size_t GOT;
static void (*FRAME)(const uint32_t *px, int w, int h, void *data);
static void *FRAME_DATA;

int cam_feed_running(void)
{
    return FEED > 0;
}

void cam_feed_stop(void)
{
    if (FEED_FD >= 0) {
        sx_unwatch(APP, FEED_FD);
        close(FEED_FD);
        FEED_FD = -1;
    }
    if (FEED > 0) {
        kill(FEED, SIGTERM);            /* the camera free again before a recording opens it */
        for (int i = 0; i < 60 && waitpid(FEED, NULL, WNOHANG) != FEED; i++)
            usleep(50000);
        if (kill(FEED, 0) == 0) {
            kill(FEED, SIGKILL);
            waitpid(FEED, NULL, 0);
        }
        FEED = 0;
    }
    free(BUF);
    BUF = NULL;
    GOT = 0;
}

static void from_feed(SxApp *app, void *data)
{
    (void) app, (void) data;
    size_t want = (size_t) FW * (size_t) FH * 4;
    ssize_t k = read(FEED_FD, (char *) BUF + GOT, want - GOT);
    if (k <= 0) {
        if (k < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        cam_feed_stop();                /* ffmpeg ended (the camera went away) */
        return;
    }
    GOT += (size_t) k;
    if (GOT < want)
        return;
    GOT = 0;
    if (FRAME)
        FRAME(BUF, FW, FH, FRAME_DATA);
}

int cam_feed_start(SxApp *app, const CamSel *c, void (*frame)(const uint32_t *px, int w, int h, void *data),
                   void *data)
{
    APP = app;
    if (FEED > 0)
        return 1;
    /* 320 wide, its shape kept (an unknown size: 16:9) */
    FW = 320;
    FH = c->w > 0 && c->h > 0 ? (320 * c->h / c->w) & ~1 : 180;
    BUF = malloc((size_t) FW * (size_t) FH * 4);
    if (!BUF)
        return 0;
    const char *in[16];
    int n = cam_args(c, in);
    char vf[64];
    snprintf(vf, sizeof vf, "fps=10,scale=%d:%d", FW, FH);
    const char *argv[40];
    int a = 0;
    argv[a++] = "ffmpeg";
    argv[a++] = "-nostdin";
    argv[a++] = "-hide_banner";
    argv[a++] = "-loglevel";
    argv[a++] = "error";
    for (int i = 0; i < n; i++)
        argv[a++] = in[i];
    argv[a++] = "-vf";
    argv[a++] = vf;
    argv[a++] = "-f";
    argv[a++] = "rawvideo";
    argv[a++] = "-pix_fmt";
    argv[a++] = "bgra";
    argv[a++] = "-";
    argv[a] = NULL;
    int p[2];
    if (pipe2(p, O_CLOEXEC)) {
        free(BUF), BUF = NULL;
        return 0;
    }
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGTERM);   /* slynxmedia gone, however: the camera let go */
        if (getppid() == 1)
            _exit(1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 2);
        dup2(p[1], 1);
        sx_close_from(3);
        execvp("ffmpeg", (char *const *) argv);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        free(BUF), BUF = NULL;
        return 0;
    }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    FEED = pid, FEED_FD = p[0], GOT = 0;
    FRAME = frame, FRAME_DATA = data;
    sx_watch(app, FEED_FD, from_feed, NULL);
    return 1;
}
