/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia: recording into projects, and editing them.
 *
 *   slynxmedia
 *
 * It starts with its projects: New project (a name, the date as it comes) or one from the list
 * (the projects folder's, newest first, and the ones opened lately from elsewhere; Elsewhere…
 * asks millerSX). Nothing to save by hand: the recordings land in the project's folder, every
 * change in the editor is kept at once. A new project's folder is made at its first recording, so
 * one left without any leaves nothing behind. The menu bar: Project, Edit, View.
 *
 * Picture: Off, the whole Screen, a Window (clicked) or a Region (dragged); Sound: what's playing
 * (Screen sound) and the Microphone, each with its level and volume, mixed. Record, Pause / Resume,
 * Stop. Everything goes into a project: a folder of its own, ~/slynxmedia/<project> (the folder is a
 * setting), named by the date and time of its first recording, renamable. The recordings in it are
 * never changed afterwards. It opens quiet: nothing is read (screen, camera, microphone, the sound's
 * levels) until ▶ Preview or Record; the microphone and the camera are off at every start too.
 *
 * Settings (~/.config/slynx/media; slynxsys → Programs → slynxmedia): projects (the folder), fps (30 / 60),
 * preview (on at start, 1); the window keeps volume-screen, volume-mic.
 *   slynxmedia --record   start a recording as set in the window, or stop it (for a key of your own:
 *                         slynxsys → Keys); slynxmedia not open: it opens and records
 *   slynxmedia --pause    pause it, or go on
 *   slynxmedia --replay   the replay buffer's last seconds into the project (it's on in slynxsys)
 *
 * The projects opened lately: ~/.local/state/slynx/media ("recent PATH" lines, the newest first), and
 * the Edit tab's sizes ("edit-sizes WIDTH PART": edit_sizes).
 *
 * SLYNXMEDIA_DEBUG=1 prints ffmpeg's command. */
#define _GNU_SOURCE
#include "edit.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/Xrender.h>

enum { P_OFF, P_SCREEN, P_WINDOW, P_REGION, N_P };
enum { S_IDLE, S_REC, S_PAUSED, S_JOINING };
#define MAX_PARTS 256

typedef struct {
    SxWidget base;
    int src;
    float shown;                        /* 0 … 1, falling slowly */
} Meter;

typedef struct {
    SxWidget base;
} Preview;

#define MAX_PROJECTS 300
#define MAX_RECENT 10

static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *menubar;
    SxWidget *tabs;                     /* Record | Edit */
    int tab;
    /* the start: New project, the projects */
    int start;                          /* shown (no project open) */
    SxWidget *st_lab_new, *st_name, *st_create, *st_note, *st_lab_list, *st_list, *st_open, *st_else;
    char pj[MAX_PROJECTS][PATH_MAX];    /* the list's projects, the newest first */
    char pj_row[MAX_PROJECTS][600];
    const char *pj_items[MAX_PROJECTS];
    int n_pj, pj_gen;
    char recent[MAX_RECENT][PATH_MAX];
    int n_recent;
    int choosing;                       /* millerSX is asked (Elsewhere…) */
    Preview *pv;
    SxWidget *lab_pic, *pic[N_P], *area, *b_preview;
    SxWidget *lab_cam, *chk_cam, *cam_dev, *b_corner[N_CORNERS], *b_size[3];
    SxWidget *lab_sound, *chk[N_SRC], *vol[N_SRC], *prog;
    char progs[33][128];                /* the dropdown's programs (0: everything); the one chosen */
    char prog_label[33][160];
    const char *prog_items[33];
    int n_prog;
    Meter *meter[N_SRC];
    SxWidget *b_rec, *b_pause, *clock;
    SxWidget *lab_proj, *proj;
    SxWidget *status;
    int mode, x, y, w, h;               /* the picture: P_*, and the part of the screen */
    int sound_ok, probed;
    int preview;                        /* live: the screen's picture, the camera's, the levels (▶ Preview /
                                         * ■; slynxsys says how it starts, off as it comes) */
    int record_after_cam;               /* Record waits for the camera's answer (its formats) */
    int state;
    /* the project: made at the first recording */
    char dir[PATH_MAX];                 /* the projects folder */
    char name[256];                     /* "" until named (the first recording, or Rename) */
    int made, by_hand;                  /* the folder is there; the name was typed (Rename) */
    /* the recording now: its parts */
    char base[PATH_MAX];                /* the project folder/"Recording N" */
    char ext[8];
    char *parts[MAX_PARTS];
    int n_parts;
    int stopping, pausing, failed, close_after;
    int auto_record;                    /* started by --record: records as soon as it can */
    /* the replay buffer (slynxsys: replay, replay-seconds): ffmpeg keeps the last seconds in pieces
     * while nothing else records; Record stops it first, then it comes back */
    SxWidget *b_save;
    int can;                            /* Record could start now */
    int replay_on, replay_stopping, replay_then_record, replay_timer;
    char replay_sig[512];               /* what it records: changed, it starts anew */
    char why[600];                      /* why it stopped early: ffmpeg's words */
    double started, before;             /* this part's start (monotonic s), the time of the parts before */
    /* the preview: the chosen part of the screen, small, kept in a pixmap (taken 5 times a second
     * while nothing is recorded, never while recording) */
    Pixmap cache;
    Picture cache_pic;
    int cw, ch;
    /* the camera: which, how it's read (asked once it's ticked), where in the picture; its newest
     * small frame for the preview */
    CamDev cams[8];
    const char *cam_names[8];
    int n_cams, cam, cam_ready, cam_probing;
    CamSel camsel;
    int corner, size_i;
    Pixmap cam_pix;
    Picture cam_pic;
    int cam_fw, cam_fh, cam_have;
} M;

static const int CAM_PCT[3] = { 18, 25, 33 };  /* S, M, L: the camera's width, in % of the picture's */

static void update(void);
static void cam_sync(void);
static void start_recording(void);
static void start_show(int on);
static void new_project(const char *name, int tab);
static void recent_note(const char *path);
static void recent_save(void);

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + t.tv_nsec / 1e9;
}

static void say(const char *t)
{
    sx_label_set(M.status, t);
    sx_window_relayout(M.win);
}

/* ---- settings ---- */
static void put(const char *key, const char *value)
{
    sx_setting_put("media", key, value);
    sx_settings_save(M.a, "media");
}

static void put_int(const char *key, int v)
{
    char b[32];
    snprintf(b, sizeof b, "%d", v);
    put(key, b);
}

static void projects_dir(char *out, size_t n)
{
    const char *s = sx_setting_get("media", "projects"), *home = getenv("HOME");
    if (!home)
        home = "/";
    if (s && *s == '~')
        snprintf(out, n, "%s%s", home, s + 1);
    else if (s && *s == '/')
        snprintf(out, n, "%s", s);
    else
        snprintf(out, n, "%s/slynxmedia", home);
}

/* ---- the project ---- */
static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static void project_path(char *out, size_t n)
{
    snprintf(out, n, "%.3800s/%.250s", M.dir, M.name);
}

static void show_project(void)
{
    char t[400];
    if (*M.name)
        snprintf(t, sizeof t, "%s", M.name);
    else
        snprintf(t, sizeof t, "%s", _("new (named at the first recording)"));
    sx_label_set(M.proj, t);
    char title[400];
    if (M.start)
        snprintf(title, sizeof title, "slynxmedia");
    else
        snprintf(title, sizeof title, "%.300s – slynxmedia", *M.name ? M.name : _("new project"));
    sx_set_title(M.a, M.win->win, title);
    sx_window_relayout(M.win);
}

/* the folder, made now if it isn't yet: named by the date and time unless renamed before */
static int make_project(void)
{
    if (M.made)
        return 1;
    if (!*M.name) {
        time_t t = time(NULL);
        strftime(M.name, sizeof M.name, "%Y-%m-%d %H-%M", localtime(&t));
    }
    char p[PATH_MAX], want[256];
    snprintf(want, sizeof want, "%s", M.name);
    project_path(p, sizeof p);
    for (int i = 2; exists(p) && i < 1000; i++) {      /* taken: "… (2)" */
        snprintf(M.name, sizeof M.name, "%.200s (%d)", want, i);
        project_path(p, sizeof p);
    }
    if (sx_mkdirs(p, 0755) != 0) {
        char t[PATH_MAX + 100];
        snprintf(t, sizeof t, _("Can't make the folder %s: %s"), p, strerror(errno));
        say(t);
        return 0;
    }
    M.made = 1;
    recent_note(p);
    show_project();
    return 1;
}

static int name_ok(const char *s)
{
    return *s && *s != '.' && !strchr(s, '/') && strlen(s) < 200;
}

static void renamed(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !text)
        return;
    char name[256];
    snprintf(name, sizeof name, "%s", text);
    sx_trim(name);
    if (!name_ok(name)) {
        say(_("A name, without / and not starting with a dot."));
        return;
    }
    if (M.made) {
        char from[PATH_MAX], to[PATH_MAX];
        project_path(from, sizeof from);
        snprintf(to, sizeof to, "%.3800s/%.250s", M.dir, name);
        if (strcmp(from, to) && exists(to)) {
            say(_("A project of that name is there already."));
            return;
        }
        if (rename(from, to) != 0) {
            char t[600];
            snprintf(t, sizeof t, _("Not renamed: %s"), strerror(errno));
            say(t);
            return;
        }
    }
    if (M.made) {                       /* the recent list follows it */
        char from[PATH_MAX];
        project_path(from, sizeof from);
        for (int i = 0; i < M.n_recent; i++)
            if (!strcmp(M.recent[i], from))
                snprintf(M.recent[i], sizeof M.recent[i], "%.3800s/%.250s", M.dir, name);
        recent_save();
    }
    snprintf(M.name, sizeof M.name, "%s", name);
    M.by_hand = 1;
    say("");
    show_project();
    if (M.made) {
        char p[PATH_MAX];
        project_path(p, sizeof p);
        edit_moved(p);
    }
}

static void on_rename(SxWidget *w, void *d)
{
    (void) w, (void) d;
    const char *b[] = { _("Cancel"), _("Rename") };
    sx_ask_text(M.a, M.win, _("Rename the project"), _("The project's name (its folder's):"), M.name, -1, b, 2,
                renamed, NULL);
}

static void on_open(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (!M.made)
        return;
    char p[PATH_MAX];
    project_path(p, sizeof p);
    /* slynx's file manager, as the other slynx programs do (xdg-open would ask the desktop-wide
     * default, which may be any other); xdg-open only where there's no millerSX */
    sx_spawn((char *const[]) { sx_in_path("millersx") ? "millersx" : "xdg-open", p, NULL }, NULL);
}

/* ---- the preview ---- */
static void preview_take(void)
{
    Preview *p = M.pv;
    int w = p->base.w, h = p->base.h;
    if (w < 2 || h < 2)
        return;
    Display *d = M.a->dpy;
    if (!M.cache || M.cw != w || M.ch != h) {
        if (M.cache_pic)
            XRenderFreePicture(d, M.cache_pic);
        if (M.cache)
            XFreePixmap(d, M.cache);
        M.cache = XCreatePixmap(d, M.a->root, (unsigned) w, (unsigned) h, (unsigned) M.a->depth);
        M.cache_pic = XRenderCreatePicture(d, M.cache, M.a->format, 0, NULL);
        M.cw = w, M.ch = h;
    }
    XRenderColor black = { 0, 0, 0, 0xffff };
    XRenderFillRectangle(d, PictOpSrc, M.cache_pic, &black, 0, 0, (unsigned) w, (unsigned) h);
    if (M.mode == P_OFF || M.w < 1 || M.h < 1)
        return;
    XRenderPictureAttributes pa = { .subwindow_mode = IncludeInferiors };
    Picture root = XRenderCreatePicture(d, M.a->root, XRenderFindVisualFormat(d, DefaultVisual(d, M.a->screen)),
                                        CPSubwindowMode, &pa);
    double s = (double) w / M.w < (double) h / M.h ? (double) w / M.w : (double) h / M.h;
    int tw = (int) (M.w * s), th = (int) (M.h * s);
    XTransform t = { { { XDoubleToFixed(1 / s), 0, XDoubleToFixed(M.x) },
                       { 0, XDoubleToFixed(1 / s), XDoubleToFixed(M.y) },
                       { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(d, root, &t);
    XRenderSetPictureFilter(d, root, FilterBilinear, NULL, 0);
    XRenderComposite(d, PictOpSrc, root, None, M.cache_pic, 0, 0, 0, 0, (w - tw) / 2, (h - th) / 2, (unsigned) tw,
                     (unsigned) th);
    XRenderFreePicture(d, root);
}

static void preview_paint(SxWidget *wd, SxCanvas *c)
{
    SxTheme *t = &M.a->theme;
    if (M.preview && M.cache_pic && M.cw == wd->w && M.ch == wd->h)
        XRenderComposite(M.a->dpy, PictOpSrc, M.cache_pic, None, c->pic, 0, 0, 0, 0, wd->x, wd->y,
                         (unsigned) wd->w, (unsigned) wd->h);
    else
        sx_fill(c, &t->surface, wd->x, wd->y, wd->w, wd->h);
    if (M.cam_have && M.preview && M.state == S_IDLE && sx_check_get(M.chk_cam)) {
        int x, y, w, h;
        if (M.mode != P_OFF && M.w > 0 && M.h > 0) {    /* in its corner of the picture, as it'll be */
            double s = (double) wd->w / M.w < (double) wd->h / M.h ? (double) wd->w / M.w : (double) wd->h / M.h;
            int tw = (int) (M.w * s), th = (int) (M.h * s), ox = wd->x + (wd->w - tw) / 2,
                oy = wd->y + (wd->h - th) / 2, m = tw / 50;
            w = tw * CAM_PCT[M.size_i] / 100;
            h = w * M.cam_fh / M.cam_fw;
            x = M.corner == CORNER_TL || M.corner == CORNER_BL ? ox + m : ox + tw - w - m;
            y = M.corner == CORNER_TL || M.corner == CORNER_TR ? oy + m : oy + th - h - m;
        } else {                        /* the camera alone: all of the preview */
            double s = (double) wd->w / M.cam_fw < (double) wd->h / M.cam_fh ? (double) wd->w / M.cam_fw
                                                                              : (double) wd->h / M.cam_fh;
            w = (int) (M.cam_fw * s), h = (int) (M.cam_fh * s);
            x = wd->x + (wd->w - w) / 2, y = wd->y + (wd->h - h) / 2;
        }
        if (w > 1 && h > 1) {
            double sx = (double) M.cam_fw / w, sy = (double) M.cam_fh / h;
            XTransform tr = { { { XDoubleToFixed(sx), 0, 0 }, { 0, XDoubleToFixed(sy), 0 }, { 0, 0, XDoubleToFixed(1) } } };
            XRenderSetPictureTransform(M.a->dpy, M.cam_pic, &tr);
            XRenderSetPictureFilter(M.a->dpy, M.cam_pic, FilterBilinear, NULL, 0);
            XRenderComposite(M.a->dpy, PictOpSrc, M.cam_pic, None, c->pic, 0, 0, 0, 0, x, y, (unsigned) w, (unsigned) h);
        }
    }
    const char *over = M.state == S_IDLE && !M.preview ? _("Preview off")
                     : M.mode == P_OFF && !sx_check_get(M.chk_cam) ? _("Sound only")
                     : M.state == S_REC ? _("Recording…")
                     : M.state == S_PAUSED ? _("Paused")
                     : !M.preview ? _("Preview off") : NULL;
    if (over) {
        int tw = sx_text_width(M.a, M.a->font_heading, over), th = sx_font_height(M.a->font_heading);
        int pad = sx_px(M.a, 10);
        int bx = wd->x + (wd->w - tw) / 2 - pad, by = wd->y + (wd->h - th) / 2 - pad;
        sx_rrect(c, &t->surface, bx, by, tw + 2 * pad, th + 2 * pad, sx_px(M.a, t->radius));
        sx_text(c, M.a->font_heading, M.state == S_REC ? &t->danger : &t->fg, bx + pad, by + pad, over);
    }
}

static const SxClass PREVIEW = { .name = "media-preview", .paint = preview_paint };

/* ---- the level meters ---- */
static void meter_paint(SxWidget *wd, SxCanvas *c)
{
    Meter *m = (Meter *) wd;
    SxTheme *t = &M.a->theme;
    int r = sx_px(M.a, t->radius);
    sx_rrect(c, &t->surface, wd->x, wd->y, wd->w, wd->h, r);
    int fw = (int) (wd->w * m->shown);
    if (fw > 0)
        sx_rrect(c, m->shown > 0.95f ? &t->danger : wd->disabled ? &t->disabled : &t->ok, wd->x, wd->y, fw, wd->h, r);
}

static const SxClass METER = { .name = "media-meter", .paint = meter_paint };

static void tick(SxApp *a, void *d)
{
    (void) d;
    for (int s = 0; s < N_SRC; s++) {
        Meter *m = M.meter[s];
        float v = meter_level(s) * sx_slider_get(M.vol[s]) / 100.0f;
        /* -60 … 0 dB across the bar */
        float pos = v > 0.001f ? 1.0f + 20.0f * log10f(v) / 60.0f : 0;
        if (pos < 0)
            pos = 0;
        if (pos > 1)
            pos = 1;
        float was = m->shown;
        m->shown = pos > m->shown ? pos : m->shown * 0.85f;
        if (m->shown < 0.01f)
            m->shown = 0;
        if (fabsf(was - m->shown) > 0.002f)
            sx_widget_redraw(&m->base);
    }
    if (M.state == S_REC || M.state == S_PAUSED) {
        double t = M.before + (M.state == S_REC && rec_running() ? now_s() - M.started : 0);
        int s = (int) t;
        static int last = -1;
        if (s != last) {
            char b[32];
            snprintf(b, sizeof b, "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
            sx_label_set(M.clock, b);
            last = s;
        }
    }
    sx_after(a, 50, tick, NULL);
}

static void preview_tick(SxApp *a, void *d)
{
    (void) d;
    if (M.state == S_IDLE && M.mode != P_OFF && M.preview) {
        preview_take();
        sx_widget_redraw(&M.pv->base);
    }
    sx_after(a, 200, preview_tick, NULL);
}

/* ---- the picture ---- */
static void area_text(void)
{
    char t[128] = "";
    if (M.mode != P_OFF)
        snprintf(t, sizeof t, M.mode == P_SCREEN ? "%d × %d" : _("%d × %d at %d, %d"), M.w, M.h, M.x, M.y);
    sx_label_set(M.area, t);
}

static void set_mode(int mode)
{
    M.mode = mode;
    for (int i = 0; i < N_P; i++)
        sx_button_set_kind(M.pic[i], i == mode ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    if (mode == P_SCREEN)
        M.x = M.y = 0, M.w = DisplayWidth(M.a->dpy, M.a->screen), M.h = DisplayHeight(M.a->dpy, M.a->screen);
    area_text();
    if (M.preview)
        preview_take();
    update();
}

static int PICK_MODE;

static void pick_now(SxApp *a, void *d)
{
    (void) d;
    int sw, sh, x, y, w, h;
    uint32_t *px = pick_screen_grab(a, &sw, &sh);
    int ok = px && pick_area(a, px, sw, sh, "slynxmedia",
                             PICK_MODE == P_WINDOW ? _("Click a window · Esc: cancel")
                                                   : _("Drag a frame · Esc: cancel"), &x, &y, &w, &h);
    free(px);
    XMapRaised(a->dpy, M.win->win);
    sx_window_present(M.win);
    if (ok) {
        M.x = x, M.y = y, M.w = w, M.h = h;
        set_mode(PICK_MODE);
    }
}

static void on_pic(SxWidget *w, void *d)
{
    (void) w;
    int mode = (int) (intptr_t) d;
    if (M.state != S_IDLE)
        return;
    if (mode == P_OFF || mode == P_SCREEN) {
        set_mode(mode);
        return;
    }
    /* our window off the screen first, so it isn't in the way (as slynxshot does) */
    PICK_MODE = mode;
    XWithdrawWindow(M.a->dpy, M.win->win, M.a->screen);
    XSync(M.a->dpy, False);
    sx_after(M.a, 350, pick_now, NULL);
}

static int fps(void)
{
    return sx_setting_int("media", "fps", 30, 1, 240) >= 60 ? 60 : 30;
}

static void show_preview_button(void)
{
    sx_button_set_text(M.b_preview, M.preview ? _("■ Preview") : _("▶ Preview"));
    sx_widget_tip(M.b_preview, M.preview ? _("Stop it: nothing is read any more")
                                         : _("The picture, the camera and the levels, live"));
}

static void cam_ask(void);

static void on_preview(SxWidget *w, void *d)
{
    (void) w, (void) d;
    M.preview = !M.preview;             /* off: nothing is read: not the screen, the camera nor the sound */
    show_preview_button();
    if (M.preview && sx_check_get(M.chk_cam) && !M.cam_ready)
        cam_ask();                      /* the camera asked now, not when it was ticked */
    if (M.preview)
        preview_take();
    update();
}

/* ---- the camera ---- */
static void cam_frame(const uint32_t *px, int w, int h, void *data)
{
    (void) data;
    Display *d = M.a->dpy;
    if (!M.cam_pix || M.cam_fw != w || M.cam_fh != h) {
        if (M.cam_pic)
            XRenderFreePicture(d, M.cam_pic);
        if (M.cam_pix)
            XFreePixmap(d, M.cam_pix);
        M.cam_pix = XCreatePixmap(d, M.a->root, (unsigned) w, (unsigned) h, (unsigned) M.a->depth);
        M.cam_pic = XRenderCreatePicture(d, M.cam_pix, M.a->format, 0, NULL);
        M.cam_fw = w, M.cam_fh = h;
    }
    XImage *im = XCreateImage(d, M.a->visual, (unsigned) M.a->depth, ZPixmap, 0, (char *) px, (unsigned) w,
                              (unsigned) h, 32, 0);
    if (!im)
        return;
    GC gc = XCreateGC(d, M.cam_pix, 0, NULL);
    XPutImage(d, M.cam_pix, gc, im, 0, 0, 0, 0, (unsigned) w, (unsigned) h);
    XFreeGC(d, gc);
    im->data = NULL;                    /* ours (cam.c's buffer), not the image's */
    XDestroyImage(im);
    M.cam_have = 1;
    sx_widget_redraw(&M.pv->base);
}

/* the camera read for the preview only while it's ticked, the preview runs and nothing records */
static void cam_sync(void)
{
    int want = sx_check_get(M.chk_cam) && M.cam_ready && M.preview && M.state == S_IDLE && !M.replay_on &&
               !rec_running();
    if (want && !cam_feed_running())
        cam_feed_start(M.a, &M.camsel, cam_frame, NULL);
    else if (!want && cam_feed_running()) {
        cam_feed_stop();
        M.cam_have = 0;
    }
}

static void cam_probed(const CamSel *sel, void *data)
{
    (void) data;
    M.camsel = *sel;
    M.cam_ready = 1, M.cam_probing = 0;
    say("");
    update();
    if (M.record_after_cam) {           /* Record was pressed before the camera answered */
        M.record_after_cam = 0;
        start_recording();
    }
}

static void cam_ask(void)
{
    if (M.cam_probing || M.n_cams == 0)
        return;
    M.cam_ready = 0, M.cam_probing = 1;
    say(_("Asking the camera…"));
    cam_probe(M.a, M.cams[M.cam].dev, cam_probed, NULL);
}

static void on_cam(SxWidget *w, void *d)
{
    (void) d;
    if (sx_check_get(w) && !M.cam_ready && M.preview)
        cam_ask();                      /* not live: asked at ▶ Preview or Record */
    update();
}

static void on_cam_dev(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_dropdown_get(w);
    if (i < 0 || i >= M.n_cams || i == M.cam)
        return;
    M.cam = i;
    put("camera", M.cams[i].dev);
    cam_feed_stop();
    M.cam_have = 0, M.cam_ready = 0;
    if (sx_check_get(M.chk_cam) && M.preview)
        cam_ask();
    update();
}

static void show_cam_buttons(void)
{
    for (int i = 0; i < N_CORNERS; i++)
        sx_button_set_kind(M.b_corner[i], i == M.corner ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    for (int i = 0; i < 3; i++)
        sx_button_set_kind(M.b_size[i], i == M.size_i ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
}

static void on_corner(SxWidget *w, void *d)
{
    (void) w;
    if (M.state != S_IDLE)
        return;
    M.corner = (int) (intptr_t) d;
    put_int("cam-corner", M.corner);
    show_cam_buttons();
    sx_widget_redraw(&M.pv->base);
}

static void on_size(SxWidget *w, void *d)
{
    (void) w;
    if (M.state != S_IDLE)
        return;
    M.size_i = (int) (intptr_t) d;
    put_int("cam-size", M.size_i);
    show_cam_buttons();
    sx_widget_redraw(&M.pv->base);
}

/* ---- sound: everything, or one program's ---- */
static void fill_programs(void *data)
{
    (void) data;
    char now[32][128];
    int n = meter_programs(now, 32), sel = 0;
    const char *want = meter_program_chosen();
    snprintf(M.progs[0], sizeof M.progs[0], "%s", "");
    snprintf(M.prog_label[0], sizeof M.prog_label[0], "%s", _("Everything"));
    M.n_prog = 1;
    for (int i = 0; i < n && M.n_prog < 33; i++, M.n_prog++) {
        snprintf(M.progs[M.n_prog], sizeof M.progs[0], "%.127s", now[i]);
        snprintf(M.prog_label[M.n_prog], sizeof M.prog_label[0], "%.127s", now[i]);
        if (*want && !strcmp(want, now[i]))
            sel = M.n_prog;
    }
    if (*want && !sel && M.n_prog < 33) {   /* chosen, quiet now: it stays, its sound comes when it plays */
        snprintf(M.progs[M.n_prog], sizeof M.progs[0], "%s", want);
        snprintf(M.prog_label[M.n_prog], sizeof M.prog_label[0], _("%s (quiet)"), want);
        sel = M.n_prog++;
    }
    for (int i = 0; i < M.n_prog; i++)
        M.prog_items[i] = M.prog_label[i];
    sx_dropdown_set_items(M.prog, M.prog_items, M.n_prog, sel);
    sx_window_relayout(M.win);
}

static void on_prog(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_dropdown_get(w);
    if (i < 0 || i >= M.n_prog)
        return;
    meter_program(M.progs[i]);
    fill_programs(NULL);
}

/* ---- sound ---- */
static void on_check(SxWidget *w, void *d)
{
    (void) w, (void) d;
    update();                           /* the levels: meters_sync */
}

static void on_vol(SxWidget *w, void *d)
{
    int s = (int) (intptr_t) d;
    put_int(s == SRC_MIC ? "volume-mic" : "volume-screen", sx_slider_get(w));
}

/* ---- recording ---- */
static void part_ended(int ok, const char *why, void *data);

static void free_parts(void)
{
    for (int i = 0; i < M.n_parts; i++)
        free(M.parts[i]);
    M.n_parts = 0;
}

/* what the window says to record, started (a recording's part, or the replay buffer); 1 started */
static int start_what(const char *file, const char *segdir, int segsec, int segwrap,
                      void (*ended)(int ok, const char *why, void *data))
{
    RecWhat w = { .picture = M.mode != P_OFF, .x = M.x, .y = M.y, .w = M.w, .h = M.h,
                  .fps = fps(),
                  .screen_sound = M.sound_ok && sx_check_get(M.chk[SRC_SCREEN]),
                  .mic = M.sound_ok && sx_check_get(M.chk[SRC_MIC]),
                  .cam = sx_check_get(M.chk_cam) && M.cam_ready, .camsel = M.camsel,
                  .corner = M.corner, .cam_pct = CAM_PCT[M.size_i], .prog_fd = -1,
                  .segdir = segdir, .segsec = segsec, .segwrap = segwrap };
    int pp[2] = { -1, -1 };
    if (w.screen_sound && *meter_program_chosen() && pipe2(pp, O_CLOEXEC) == 0) {
        fcntl(pp[1], F_SETFL, O_NONBLOCK);  /* written from the main loop, never waited for */
        if (meter_capture_start(pp[1]))
            w.prog_fd = pp[0];
        else
            close(pp[1]);
    }
    for (int s = 0; s < N_SRC; s++)
        w.vol[s] = sx_slider_get(M.vol[s]);
    if (w.cam) {                        /* the preview lets go of the camera first */
        cam_feed_stop();
        M.cam_have = 0;
    }
    int started = rec_start(M.a, &w, file, ended, NULL);
    if (pp[0] >= 0)
        close(pp[0]);                   /* ffmpeg has its own copy */
    if (!started)
        meter_capture_stop();
    return started;
}

static int next_part(void)
{
    if (M.n_parts >= MAX_PARTS) {
        say(_("Too many pauses in one recording."));
        return 0;
    }
    char file[PATH_MAX + 64];
    snprintf(file, sizeof file, "%s (part %d).%s", M.base, M.n_parts + 1, M.ext);
    if (!start_what(file, NULL, 0, 0, part_ended)) {
        say(_("The recording didn't start (is ffmpeg there?)."));
        return 0;
    }
    M.parts[M.n_parts++] = strdup(file);
    M.started = now_s();
    return 1;
}

static void joined(int ok, const char *why, void *data)
{
    (void) data;
    char t[PATH_MAX + 700];
    const char *slash = strrchr(M.base, '/');
    if (ok) {
        if (M.failed)
            snprintf(t, sizeof t, _("Stopped early (%s), saved: %s.%s"), M.why, slash ? slash + 1 : M.base, M.ext);
        else
            snprintf(t, sizeof t, _("Saved: %s.%s"), slash ? slash + 1 : M.base, M.ext);
        for (int i = 0; i < M.n_parts; i++)
            free(M.parts[i]);
        M.n_parts = 0;
    } else {
        snprintf(t, sizeof t, _("The parts couldn't be joined, they're in the project: %s"), why);
        free_parts();
    }
    say(t);
    M.state = S_IDLE;
    M.stopping = M.pausing = 0;
    update();
    if (M.close_after)                  /* saved: the program ends (from here, not after an X event) */
        M.a->quit = 1;
}

static void finish_recording(void)
{
    if (!M.n_parts) {                   /* nothing recorded: a project folder made just now goes again */
        char p[PATH_MAX];
        project_path(p, sizeof p);
        if (M.made && rmdir(p) == 0) {  /* (only an empty one: rmdir never takes a file) */
            M.made = 0;
            if (!M.by_hand)             /* a date name is made afresh next time */
                *M.name = 0;
            show_project();
        }
        M.state = S_IDLE;
        M.stopping = M.pausing = 0;
        update();
        if (M.close_after)
            M.a->quit = 1;
        return;
    }
    M.state = S_JOINING;
    update();
    say(_("Saving…"));
    char out[PATH_MAX + 16];
    snprintf(out, sizeof out, "%s.%s", M.base, M.ext);
    if (!rec_join(M.a, M.parts, M.n_parts, out, 0, joined, NULL))
        joined(0, _("ffmpeg didn't start."), NULL);
}

static void part_ended(int ok, const char *why, void *data)
{
    (void) data;
    meter_capture_stop();               /* one program's sound: its pipe closed */
    M.before += now_s() - M.started;
    if (!ok) {                          /* this part is no good: away from the list, the reason shown */
        if (M.n_parts > 0) {
            unlink(M.parts[M.n_parts - 1]);
            free(M.parts[--M.n_parts]);
        }
        char t[700];
        snprintf(M.why, sizeof M.why, "%s", why);
        snprintf(t, sizeof t, "%s", M.why);
        say(t);
        M.failed = 1;
        finish_recording();
        return;
    }
    if (M.pausing && !M.stopping) {
        M.pausing = 0;
        M.state = S_PAUSED;
        update();
        return;
    }
    if (!M.stopping) {                  /* it ended by itself: whatever's there is kept */
        M.failed = 1;
        snprintf(M.why, sizeof M.why, "%s", *why ? why : _("ffmpeg ended by itself"));
    }
    finish_recording();
}

static void replay_stop(void);

/* a file in dir called stem, or stem and more ("Recording 1.mkv", "Recording 1 (part 1) (screen).mkv"
 * a crash left): taken */
static int name_used(const char *dir, const char *stem)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    size_t l = strlen(stem);
    int used = 0;
    while (d && !used && (e = readdir(d)))
        used = !strncmp(e->d_name, stem, l) && (e->d_name[l] == '.' || e->d_name[l] == ' ');
    if (d)
        closedir(d);
    return used;
}

static void start_recording(void)
{
    if (M.replay_on) {                  /* the replay buffer lets go first; then this starts */
        M.replay_then_record = 1;
        replay_stop();
        return;
    }
    if (sx_check_get(M.chk_cam) && !M.cam_ready && M.n_cams) {
        M.record_after_cam = 1;         /* its formats first; cam_probed starts it */
        cam_ask();
        return;
    }
    if (!make_project())
        return;
    char proj[PATH_MAX];
    project_path(proj, sizeof proj);
    int cam = sx_check_get(M.chk_cam) && M.cam_ready;
    /* a video: MKV; sound only: FLAC, or an MKA when it's two tracks (FLAC holds one) */
    int sounds = M.sound_ok ? sx_check_get(M.chk[SRC_SCREEN]) + sx_check_get(M.chk[SRC_MIC]) : 0;
    snprintf(M.ext, sizeof M.ext, "%s", M.mode != P_OFF || cam ? "mkv" : sounds > 1 ? "mka" : "flac");
    for (int i = 1; i < 100000; i++) {  /* the next free "Recording N": no file of any kind called so */
        char stem[64];
        snprintf(stem, sizeof stem, "%s %d", _("Recording"), i);
        snprintf(M.base, sizeof M.base, "%.4000s/%s", proj, stem);
        if (!name_used(proj, stem))
            break;
    }
    free_parts();
    M.before = 0, M.failed = 0, M.stopping = M.pausing = 0;
    if (!next_part())
        return;
    M.state = S_REC;
    say("");
    sx_label_set(M.clock, "00:00:00");
    update();
}

static void on_record(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (M.state == S_IDLE) {
        start_recording();
    } else if (M.state == S_REC) {
        M.stopping = 1;
        rec_stop();                     /* part_ended → finish_recording */
        update();
    } else if (M.state == S_PAUSED) {
        M.stopping = 1;
        finish_recording();
    }
}

static void on_pause(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (M.state == S_REC && rec_running() && !M.stopping) {
        M.pausing = 1;
        rec_stop();
        update();
    } else if (M.state == S_PAUSED) {
        if (next_part()) {
            M.state = S_REC;
            update();
        }
    }
}

/* ---- the replay buffer ---- */
static int replay_seconds(void)
{
    return sx_setting_int("media", "replay-seconds", 30, 10, 600);
}

static void replay_dir(char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (c && *c == '/')
        snprintf(out, n, "%s/slynxmedia/replay", c);
    else
        snprintf(out, n, "%s/.cache/slynxmedia/replay", h ? h : "/tmp");
}

/* what the window says to record, as one line: changed, the buffer starts anew with it */
static void what_sig(char *out, size_t n)
{
    snprintf(out, n, "%d %d %d %d %d %d %d %d %d %d %s %d %d %d %d %s %d", M.mode, M.x, M.y, M.w, M.h, fps(),
             M.sound_ok && sx_check_get(M.chk[SRC_SCREEN]), M.sound_ok && sx_check_get(M.chk[SRC_MIC]),
             sx_slider_get(M.vol[SRC_SCREEN]), sx_slider_get(M.vol[SRC_MIC]), meter_program_chosen(),
             sx_check_get(M.chk_cam) && M.cam_ready, M.corner, M.size_i, M.cam, M.camsel.fmt, replay_seconds());
}

static void replay_ended(int ok, const char *why, void *data);
static void replay_sync_soon(void);

static void replay_stop(void)
{
    if (!M.replay_on || M.replay_stopping)
        return;
    M.replay_stopping = 1;
    rec_stop();                         /* replay_ended follows */
}

static void replay_start(void)
{
    char dir[PATH_MAX];
    replay_dir(dir, sizeof dir);
    if (sx_mkdirs(dir, 0700) != 0)
        return;
    DIR *d = opendir(dir);              /* the last run's pieces away (only ours: piece-NNN.mkv / .ts) */
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (!strncmp(e->d_name, "piece-", 6) && (strstr(e->d_name, ".mkv") || strstr(e->d_name, ".ts"))) {
            char p[PATH_MAX + 300];
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            unlink(p);
        }
    if (d)
        closedir(d);
    int sec = replay_seconds();
    if (sx_check_get(M.chk_cam) && M.cam_ready) {
        cam_feed_stop();                /* the buffer has the camera now */
        M.cam_have = 0;
    }
    if (start_what("", dir, 2, sec / 2 + 3, replay_ended)) {
        M.replay_on = 1;
        what_sig(M.replay_sig, sizeof M.replay_sig);
    }
}

static void replay_ended(int ok, const char *why, void *data)
{
    (void) data;
    meter_capture_stop();
    int asked = M.replay_stopping;
    M.replay_on = M.replay_stopping = 0;
    if (!ok && !asked) {
        char t[700];
        snprintf(t, sizeof t, _("The replay buffer stopped: %s"), why);
        say(t);
    }
    if (M.replay_then_record) {
        M.replay_then_record = 0;
        start_recording();
        return;
    }
    update();
}

static void replay_sync(SxApp *a, void *d)
{
    (void) a, (void) d;
    M.replay_timer = -1;
    int want = sx_setting_bool("media", "replay", 0) && M.probed && M.state == S_IDLE && M.can &&
               !M.replay_then_record && !M.start;
    if (M.replay_on && !M.replay_stopping) {
        char sig[512];
        what_sig(sig, sizeof sig);
        if (!want || strcmp(sig, M.replay_sig))
            replay_stop();              /* off, or something changed: anew (replay_ended → update → here) */
    } else if (want && !M.replay_on && !rec_running()) {
        replay_start();
        update();
    }
}

static void replay_sync_soon(void)     /* after the clicks settle */
{
    if (M.replay_timer >= 0)
        sx_after_cancel(M.a, M.replay_timer);
    M.replay_timer = sx_after(M.a, 600, replay_sync, NULL);
}

static char REPLAY_OUT[PATH_MAX + 64];

static void replay_saved(int ok, const char *why, void *data)
{
    (void) data;
    char t[PATH_MAX + 700];
    const char *slash = strrchr(REPLAY_OUT, '/');
    if (ok)
        snprintf(t, sizeof t, _("Saved: %s"), slash ? slash + 1 : REPLAY_OUT);
    else
        snprintf(t, sizeof t, _("The last seconds couldn't be saved: %s"), why);
    say(t);
    show_project();
}

/* the last N seconds into the project, as "Replay N.mkv" (the pieces stay: it goes on keeping) */
static void replay_save(void)
{
    if (!M.replay_on || M.state != S_IDLE) {
        say(_("The replay buffer isn't running."));
        return;
    }
    char dir[PATH_MAX];
    replay_dir(dir, sizeof dir);
    if (!make_project())
        return;
    char proj[PATH_MAX];
    project_path(proj, sizeof proj);
    for (int i = 1; i < 100000; i++) {
        snprintf(REPLAY_OUT, sizeof REPLAY_OUT, "%.4000s/%s %d.mkv", proj, _("Replay"), i);
        if (!exists(REPLAY_OUT))
            break;
    }
    say(_("Saving…"));
    int r = rec_replay_save(M.a, dir, replay_seconds(), REPLAY_OUT, replay_saved, NULL);
    if (r < 0) {
        say(_("Nothing kept yet."));
        if (M.made && rmdir(proj) == 0) {   /* a project folder made just now for it goes again */
            M.made = 0;
            if (!M.by_hand)
                *M.name = 0;
            show_project();
        }
    } else if (!r) {
        replay_saved(0, _("ffmpeg didn't start."), NULL);
    }
}

static void on_save(SxWidget *w, void *d)
{
    (void) w, (void) d;
    replay_save();
}

/* ---- the tabs ---- */
static void record_shown(int on)        /* the Record tab's widgets (update() sets the ones that depend) */
{
    SxWidget *all[] = { &M.pv->base, M.lab_pic, M.area, M.lab_cam, M.chk_cam, M.cam_dev, M.lab_sound, M.prog,
                        M.b_preview, M.b_rec, M.b_pause, M.clock, M.b_save, M.lab_proj, M.proj };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        sx_widget_show(all[i], on);
    for (int i = 0; i < N_P; i++)
        sx_widget_show(M.pic[i], on);
    for (int i = 0; i < N_CORNERS; i++)
        sx_widget_show(M.b_corner[i], on);
    for (int i = 0; i < 3; i++)
        sx_widget_show(M.b_size[i], on);
    for (int s = 0; s < N_SRC; s++) {
        sx_widget_show(M.chk[s], on);
        sx_widget_show(M.vol[s], on);
        sx_widget_show(&M.meter[s]->base, on);
    }
}

static void on_tab(SxWidget *w, void *d)
{
    (void) d;
    int t = sx_tabs_get(w);
    if (t == M.tab)
        return;
    if (t == 1 && M.state != S_IDLE) {  /* not while it records */
        sx_tabs_set(w, 0);
        say(_("It's recording: Edit after it's saved."));
        return;
    }
    M.tab = t;
    if (t == 1 && M.preview)            /* the Record tab's live preview rests meanwhile */
        on_preview(NULL, NULL);
    record_shown(t == 0);
    char p[PATH_MAX];
    project_path(p, sizeof p);
    edit_project(M.made ? p : "");
    edit_show(t == 1);
    say("");
    if (t == 0)
        update();
    sx_window_relayout(M.win);
}

void edit_say(const char *t)
{
    say(t);
}

static void act(SxMenu *m, int item, void *data);

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w, (void) data;
    if (state & ControlMask) {
        const char *what = NULL;
        switch (ks) {
        case XK_n: case XK_N: what = "new"; break;
        case XK_o: case XK_O: what = "open"; break;
        case XK_w: case XK_W: what = "close"; break;
        case XK_q: case XK_Q: what = "quit"; break;
        case XK_e: case XK_E: what = !M.start && M.tab == 1 ? "export" : NULL; break;
        }
        if (what) {
            act(NULL, 0, (void *) what);
            return 1;
        }
    }
    return !M.start && M.tab == 1 && edit_key(ks, state);
}

/* ---- what can be clicked now ---- */
static void update(void)
{
    int idle = M.state == S_IDLE;
    int sound = M.sound_ok && (sx_check_get(M.chk[SRC_SCREEN]) || sx_check_get(M.chk[SRC_MIC]));
    int picture = M.mode != P_OFF && *rec_video_encoder();
    int cam = sx_check_get(M.chk_cam) && M.n_cams && *rec_video_encoder();   /* asked at Record if need be */
    int can = M.probed && (picture || sound || cam) && !(M.mode != P_OFF && !*rec_video_encoder());
    M.can = can;
    for (int i = 0; i < N_P; i++)       /* the chosen one stays lit (clicks wait until it's idle) */
        sx_widget_disable(M.pic[i], !idle && i != M.mode);
    /* the levels: only live (▶ Preview) or while recording; the microphone only when ticked */
    for (int s = 0; s < N_SRC; s++) {
        int on = M.sound_ok && sx_check_get(M.chk[s]) && (M.preview || M.state == S_REC);
        meter_listen(s, on);
        sx_widget_disable(&M.meter[s]->base, !on);
    }
    sx_widget_disable(M.chk_cam, !idle || M.n_cams == 0);
    sx_widget_disable(M.cam_dev, !idle || M.n_cams == 0);
    for (int i = 0; i < N_CORNERS; i++)     /* the chosen ones stay lit while recording */
        sx_widget_disable(M.b_corner[i], M.mode == P_OFF || (!idle && i != M.corner));
    for (int i = 0; i < 3; i++)
        sx_widget_disable(M.b_size[i], M.mode == P_OFF || (!idle && i != M.size_i));
    sx_widget_disable(M.b_preview, !idle);
    for (int s = 0; s < N_SRC; s++) {
        sx_widget_disable(M.chk[s], !idle || !M.sound_ok);
        sx_widget_disable(M.vol[s], !idle || !M.sound_ok);
    }
    sx_widget_disable(M.prog, !idle || !M.sound_ok || !sx_check_get(M.chk[SRC_SCREEN]));
    sx_button_set_text(M.b_rec, idle ? _("● Record") : _("■ Stop"));
    sx_button_set_kind(M.b_rec, idle ? SX_BUTTON_ACCENT : SX_BUTTON_DANGER);
    sx_widget_disable(M.b_rec, idle ? !can : M.state == S_JOINING || M.stopping);
    sx_button_set_text(M.b_pause, M.state == S_PAUSED ? _("Resume") : _("Pause"));
    sx_widget_disable(M.b_pause, !(M.state == S_REC || M.state == S_PAUSED) || M.stopping || M.pausing);
    sx_widget_show(M.clock, !idle);
    if (idle && M.probed && M.mode != P_OFF && !*rec_video_encoder())
        say(_("No video encoder works with this ffmpeg: only sound can be recorded."));
    media_tray_set(M.state == S_REC ? TRAY_REC : M.state == S_PAUSED ? TRAY_PAUSED
                 : M.replay_on && !M.replay_stopping ? TRAY_REPLAY : TRAY_NONE);
    int rp = sx_setting_bool("media", "replay", 0);
    char st[96];
    snprintf(st, sizeof st, _("Save the last %d s"), replay_seconds());
    sx_button_set_text(M.b_save, st);
    sx_widget_show(M.b_save, rp && idle);
    sx_widget_disable(M.b_save, !M.replay_on || M.replay_stopping);
    show_project();
    cam_sync();
    replay_sync_soon();
    if (M.tab == 1 || M.start)          /* the Edit tab or the start is shown: Record's widgets stay hidden */
        record_shown(0);
    sx_widget_redraw(&M.pv->base);
    sx_window_relayout(M.win);
}

/* ---- commands from outside: slynxmedia --record / --pause (a key of your own), the tray ---- */
enum { CMD_RECORD = 1, CMD_PAUSE = 2, CMD_REPLAY = 3 };

static void command(int cmd)
{
    if (cmd == CMD_RECORD) {
        if (M.start)                    /* nothing open: a new project (named by the date) */
            new_project("", 0);
        if (M.state == S_IDLE) {
            update();                   /* what can be recorded, as the window shows it */
            if (!M.b_rec->disabled)
                start_recording();
        } else if (M.state == S_REC || M.state == S_PAUSED) {
            on_record(NULL, NULL);      /* stop and save */
        }
    } else if (cmd == CMD_PAUSE) {
        on_pause(NULL, NULL);
    } else if (cmd == CMD_REPLAY) {
        replay_save();
    }
}

static void tray_click(void)            /* a recording: stop it; the replay buffer: save it */
{
    if (M.state == S_REC || M.state == S_PAUSED)
        command(CMD_RECORD);
    else if (M.replay_on)
        replay_save();
}

/* ---- the projects opened lately ---- */
static void state_path(char *out, size_t n)
{
    const char *x = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/media", x);
    else
        snprintf(out, n, "%s/.local/state/slynx/media", h ? h : "/tmp");
}

static void recent_load(void)
{
    char p[PATH_MAX], l[PATH_MAX + 16];
    state_path(p, sizeof p);
    FILE *f = fopen(p, "re");
    M.n_recent = 0;
    while (f && fgets(l, sizeof l, f) && M.n_recent < MAX_RECENT) {
        l[strcspn(l, "\n")] = 0;
        if (!strncmp(l, "recent /", 8) && sx_fits(M.recent[M.n_recent], "%s", l + 7))
            M.n_recent++;
        int side, part;
        if (sscanf(l, "edit-sizes %d %d", &side, &part) == 2)
            edit_set_sizes(side, part);
    }
    if (f)
        fclose(f);
}

static void recent_save(void)
{
    char p[PATH_MAX], tmp[PATH_MAX + 8];
    state_path(p, sizeof p);
    char *slash = strrchr(p, '/');
    if (slash) {
        *slash = 0;
        sx_mkdirs(p, 0700);
        *slash = '/';
    }
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "we");
    if (!f)
        return;
    int side, part;
    edit_sizes(&side, &part);
    if (side != SIDE_W || part != PV_PART)
        fprintf(f, "edit-sizes %d %d\n", side, part);
    for (int i = 0; i < M.n_recent; i++)
        fprintf(f, "recent %s\n", M.recent[i]);
    if (fclose(f) == 0)
        rename(tmp, p);
}

void main_state_save(void)
{
    recent_save();
}

static void recent_note(const char *path)  /* to the top */
{
    char keep[MAX_RECENT][PATH_MAX];
    int k = 0;
    snprintf(keep[k++], sizeof keep[0], "%s", path);
    for (int i = 0; i < M.n_recent && k < MAX_RECENT; i++)
        if (strcmp(M.recent[i], path))
            snprintf(keep[k++], sizeof keep[0], "%s", M.recent[i]);
    memcpy(M.recent, keep, sizeof keep[0] * (size_t) k);
    M.n_recent = k;
    recent_save();
}

/* ---- the start: the projects ---- */
static const char *const MEDIA_EXT[] = { ".mkv", ".mka", ".flac", ".mp4", ".webm", ".opus", ".mp3", ".wav" };

static int is_recording(const char *n)    /* "Recording 3.mkv", "Replay 1.mkv" */
{
    if (strncmp(n, "Recording ", 10) && strncmp(n, "Replay ", 7))
        return 0;
    const char *dot = strrchr(n, '.');
    for (size_t i = 0; dot && i < sizeof MEDIA_EXT / sizeof MEDIA_EXT[0]; i++)
        if (!strcmp(dot, MEDIA_EXT[i]))
            return 1;
    return 0;
}

static int count_recordings(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d)))
        n += is_recording(e->d_name);
    if (d)
        closedir(d);
    return n;
}

static time_t PJ_TIME[MAX_PROJECTS];
static int by_time(const void *a, const void *b)
{
    time_t x = PJ_TIME[*(const int *) a], y = PJ_TIME[*(const int *) b];
    return x > y ? -1 : x < y;
}

static void pj_row(int i, int n, const char *len)
{
    const char *slash = strrchr(M.pj[i], '/');
    char when[64] = "";
    struct stat st;
    if (stat(M.pj[i], &st) == 0)
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&st.st_mtime));
    snprintf(M.pj_row[i], sizeof M.pj_row[i], "%.300s\t%s\t%d\t%s", slash ? slash + 1 : M.pj[i], when, n, len);
}

/* the lengths, in the background (ffprobe on each recording): "dir\tN\tseconds" lines */
static void pj_lengths(SxApp *a, int code, const char *out, void *data)
{
    (void) a, (void) code;
    if ((int) (intptr_t) data != M.pj_gen)
        return;                         /* listed anew meanwhile */
    const char *pos = out ? out : "";
    char line[PATH_MAX + 64];
    while (sx_next_line(&pos, line, sizeof line)) {
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2)
            continue;
        *t1 = 0;
        int n = atoi(t1 + 1);
        double sec = atof(t2 + 1);
        int s = (int) (sec + 0.5);
        char len[32];
        if (s >= 3600)
            snprintf(len, sizeof len, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
        else
            snprintf(len, sizeof len, "%d:%02d", s / 60, s % 60);
        for (int i = 0; i < M.n_pj; i++)
            if (!strcmp(M.pj[i], line))
                pj_row(i, n, n ? len : "");
    }
    int sel = sx_list_get(M.st_list);
    sx_list_set_items(M.st_list, M.pj_items, M.n_pj, sel);
}

static void projects_scan(void)
{
    char dir[PATH_MAX];
    projects_dir(dir, sizeof dir);
    int n = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_PROJECTS) {
        if (e->d_name[0] == '.')
            continue;
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof p, "%.3800s/%.250s", dir, e->d_name);
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode))
            snprintf(M.pj[n], sizeof M.pj[0], "%s", p), PJ_TIME[n++] = st.st_mtime;
    }
    if (d)
        closedir(d);
    for (int i = 0; i < M.n_recent && n < MAX_PROJECTS; i++) {   /* opened lately from elsewhere */
        struct stat st;
        int dup = 0;
        for (int k = 0; k < n && !dup; k++)
            dup = !strcmp(M.pj[k], M.recent[i]);
        if (!dup && stat(M.recent[i], &st) == 0 && S_ISDIR(st.st_mode))
            snprintf(M.pj[n], sizeof M.pj[0], "%s", M.recent[i]), PJ_TIME[n++] = st.st_mtime;
    }
    int order[MAX_PROJECTS];
    for (int i = 0; i < n; i++)
        order[i] = i;
    qsort(order, (size_t) n, sizeof order[0], by_time);
    static char sorted[MAX_PROJECTS][PATH_MAX];
    for (int i = 0; i < n; i++)
        memcpy(sorted[i], M.pj[order[i]], sizeof sorted[0]);
    memcpy(M.pj, sorted, sizeof sorted[0] * (size_t) n);
    M.n_pj = n;
    for (int i = 0; i < n; i++) {
        pj_row(i, count_recordings(M.pj[i]), "…");
        M.pj_items[i] = M.pj_row[i];
    }
    sx_list_set_items(M.st_list, M.pj_items, n, n ? 0 : -1);
    sx_widget_disable(M.st_open, !n);
    /* their lengths, in the background */
    M.pj_gen++;
    static const char script[] =
        "for d; do n=0; t=0; for f in \"$d\"/Recording* \"$d\"/Replay*; do [ -f \"$f\" ] || continue;"
        " case \"$f\" in *.mkv|*.mka|*.flac|*.mp4|*.webm|*.opus|*.mp3|*.wav) ;; *) continue ;; esac;"
        " s=$(ffprobe -v error -show_entries format=duration -of csv=p=0 \"$f\" 2>/dev/null);"
        " n=$((n+1)); t=$(awk -v a=\"$t\" -v b=\"$s\" 'BEGIN { print a + b }'); done;"
        " printf '%s\\t%s\\t%s\\n' \"$d\" \"$n\" \"$t\"; done";
    char **argv = calloc((size_t) n + 5, sizeof *argv);
    if (!argv)
        return;
    int k = 0;
    argv[k++] = "sh", argv[k++] = "-c", argv[k++] = (char *) script, argv[k++] = "sh";
    for (int i = 0; i < n; i++)
        argv[k++] = M.pj[i];
    if (n)
        sx_run_async(M.a, argv, NULL, NULL, SX_RUN_QUIET, pj_lengths, (void *) (intptr_t) M.pj_gen);
    free(argv);
}

static void date_name(char *out, size_t n)
{
    time_t t = time(NULL);
    strftime(out, n, "%Y-%m-%d %H-%M", localtime(&t));
}

static void start_show(int on)
{
    M.start = on;
    SxWidget *st[] = { M.st_lab_new, M.st_name, M.st_create, M.st_note, M.st_lab_list, M.st_list, M.st_open,
                       M.st_else };
    for (size_t i = 0; i < sizeof st / sizeof st[0]; i++)
        sx_widget_show(st[i], on);
    sx_widget_show(M.tabs, !on);
    if (on) {
        record_shown(0);
        edit_show(0);
        char dn[64];
        date_name(dn, sizeof dn);
        sx_entry_set(M.st_name, dn);
        sx_entry_select(M.st_name, 0, -1);
        projects_scan();
        sx_window_focus(M.win, M.st_name);
    } else {
        record_shown(M.tab == 0);
        edit_show(M.tab == 1);
        if (M.tab == 1) {
            char p[PATH_MAX];
            project_path(p, sizeof p);
            edit_project(M.made ? p : "");
        }
    }
    say("");
    update();
}

static void show_tab(int t)
{
    if (t == M.tab) {
        update();
        return;
    }
    sx_tabs_set(M.tabs, t);
    on_tab(M.tabs, NULL);
}

/* a new one: its name now, its folder at the first recording */
static void new_project(const char *name, int tab)
{
    char nm[256];
    snprintf(nm, sizeof nm, "%s", name);
    sx_trim(nm);
    if (*nm && !name_ok(nm)) {
        say(_("A name, without / and not starting with a dot."));
        return;
    }
    projects_dir(M.dir, sizeof M.dir);  /* the folder slynxsys says now */
    snprintf(M.name, sizeof M.name, "%s", nm);
    char p[PATH_MAX];
    project_path(p, sizeof p);
    if (*nm && exists(p)) {
        say(_("A project of that name is there already: open it from the list."));
        return;
    }
    M.made = 0, M.by_hand = *nm != 0;
    start_show(0);
    show_tab(tab);
}

static void open_project(const char *path, int tab)
{
    const char *slash = strrchr(path, '/');
    struct stat st;
    if (!slash || !slash[1] || stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        say(_("That project isn't there any more."));
        return;
    }
    snprintf(M.dir, sizeof M.dir, "%.*s", (int) (slash - path), path);
    snprintf(M.name, sizeof M.name, "%s", slash + 1);
    M.made = 1, M.by_hand = 1;
    recent_note(path);
    if (!M.start && M.tab == 1)         /* the editor on it now */
        edit_project(path);
    start_show(0);
    show_tab(tab);
}

static int can_leave(void)
{
    if (M.state != S_IDLE) {
        say(_("It's recording: stop it first."));
        return 0;
    }
    return 1;
}

static void close_project(void)        /* back to the start */
{
    if (M.start || !can_leave())
        return;
    if (M.preview)
        on_preview(NULL, NULL);
    replay_stop();
    edit_project("");
    start_show(1);
}

static void on_create(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char dn[64];
    date_name(dn, sizeof dn);
    const char *t = sx_entry_get(M.st_name);
    new_project(strcmp(t, dn) ? t : "", 0);     /* the date as it came: made afresh at the recording */
}

static void on_pj_open(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int i = sx_list_get(M.st_list);
    if (i >= 0 && i < M.n_pj)
        open_project(M.pj[i], 1);
}

static void on_pj_activate(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row >= 0 && row < M.n_pj)
        open_project(M.pj[row], 1);
}

static void else_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    M.choosing = 0;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (*p && can_leave())
        open_project(p, 1);
}

static void on_elsewhere(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (M.choosing)
        return;
    char start[PATH_MAX];
    projects_dir(start, sizeof start);
    char *argv[] = { "millersx", "--choose", "folder", start, NULL };
    if (sx_run_async(M.a, argv, NULL, NULL, SX_RUN_QUIET, else_chosen, NULL) >= 0)
        M.choosing = 1;
    else
        say(_("millerSX isn't there to choose a folder."));
}

/* ---- Import…: a file from disk copied into the project (the folder made now if need be) ---- */
static struct {
    char proj[PATH_MAX], part[PATH_MAX], dst[PATH_MAX], name[256];
    int busy;
} IM;

static void import_show(void)           /* the Edit tab on it, the file chosen in the list */
{
    char p[PATH_MAX];
    project_path(p, sizeof p);
    if (M.start || strcmp(p, IM.proj))
        return;                         /* another project open by now */
    if (M.tab == 1)
        edit_project(p);
    else if (M.state == S_IDLE)
        show_tab(1);
    edit_pick(IM.name);
}

static void import_copied(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) d;
    IM.busy = 0;
    if (code != 0 || rename(IM.part, IM.dst) != 0) {
        unlink(IM.part);
        char t[600];
        snprintf(t, sizeof t, _("%.200s couldn't be copied: %.300s"), IM.name,
                 out && *out ? out : strerror(errno));
        t[strcspn(t, "\n")] = 0;
        say(t);
        return;
    }
    char t[400];
    snprintf(t, sizeof t, _("%.250s is in the project."), IM.name);
    say(t);
    import_show();
}

static void import_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    M.choosing = 0;
    char src[PATH_MAX];
    snprintf(src, sizeof src, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*src || M.start)
        return;
    const char *base = strrchr(src, '/');
    base = base ? base + 1 : src;
    if (!media_is_file(base)) {
        say(_("Not a file it takes (mp4, mov, mkv, webm, mp3, m4a, wav, ogg, opus, flac, png, jpg, webp)."));
        return;
    }
    if (!make_project())
        return;
    project_path(IM.proj, sizeof IM.proj);
    size_t pl = strlen(IM.proj);
    if (!strncmp(src, IM.proj, pl) && src[pl] == '/' && !strchr(src + pl + 1, '/')) {
        snprintf(IM.name, sizeof IM.name, "%.250s", base);      /* in the project already */
        import_show();
        return;
    }
    /* its name, or "name (2).mp4" when that's taken */
    char stem[256], ext[32] = "";
    snprintf(stem, sizeof stem, "%.250s", base);
    char *dot = strrchr(stem, '.');
    if (dot && strlen(dot) < sizeof ext) {
        snprintf(ext, sizeof ext, "%s", dot);
        *dot = 0;
    }
    snprintf(IM.name, sizeof IM.name, "%.250s", base);
    snprintf(IM.dst, sizeof IM.dst, "%.3800s/%.250s", IM.proj, IM.name);
    for (int i = 2; exists(IM.dst) && i < 1000; i++) {
        snprintf(IM.name, sizeof IM.name, "%.200s (%d)%s", stem, i, ext);
        snprintf(IM.dst, sizeof IM.dst, "%.3800s/%.250s", IM.proj, IM.name);
    }
    /* copied under a hidden name first: the list never shows half a file */
    snprintf(IM.part, sizeof IM.part, "%.3800s/.%.250s.part", IM.proj, IM.name);
    char *argv[] = { "cp", "--", src, IM.part, NULL };
    if (sx_run_async(M.a, argv, NULL, NULL, SX_RUN_STDERR, import_copied, NULL) < 0) {
        say(_("cp couldn't be started."));
        return;
    }
    IM.busy = 1;
    char t[400];
    snprintf(t, sizeof t, _("Copying %.250s…"), IM.name);
    say(t);
}

void main_import(void)
{
    if (M.start || M.choosing)
        return;
    if (IM.busy) {
        say(_("Still copying the last one."));
        return;
    }
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (home && *home ? home : "/"), NULL };
    if (sx_run_async(M.a, argv, NULL, NULL, SX_RUN_QUIET, import_chosen, NULL) >= 0)
        M.choosing = 1;
    else
        say(_("millerSX isn't there to choose a file."));
}

/* ---- the menu bar ---- */
static void act(SxMenu *m, int item, void *data)
{
    (void) m, (void) item;
    const char *w = data;
    if (!strcmp(w, "new") || !strcmp(w, "open")) {
        if (M.start)
            sx_window_focus(M.win, !strcmp(w, "new") ? M.st_name : M.st_list);
        else
            close_project();
    } else if (!strcmp(w, "elsewhere")) {
        if (can_leave())
            on_elsewhere(NULL, NULL);
    } else if (!strcmp(w, "rename")) {
        on_rename(NULL, NULL);
    } else if (!strcmp(w, "folder")) {
        on_open(NULL, NULL);
    } else if (!strcmp(w, "close")) {
        close_project();
    } else if (!strcmp(w, "quit")) {
        if (M.win->on_close)
            M.win->on_close(M.win, NULL);
    } else if (!strcmp(w, "import")) {
        main_import();
    } else if (!strcmp(w, "record")) {
        show_tab(0);
    } else if (!strcmp(w, "edit")) {
        show_tab(1);
    } else {
        edit_command(w);
    }
}

static void act_recent(SxMenu *m, int item, void *data)
{
    (void) m, (void) item;
    int i = (int) (intptr_t) data;
    if (i >= 0 && i < M.n_recent && can_leave()) {
        char p[PATH_MAX];
        snprintf(p, sizeof p, "%s", M.recent[i]);
        open_project(p, 1);
    }
}

static SxMenu *menu_project(SxWidget *w, void *d)
{
    (void) w, (void) d;
    SxMenu *m = sx_menu_new(M.a);
    int idle = M.state == S_IDLE;
    sx_menu_add(m, _("New project\tCtrl+N"), act, "new");
    sx_menu_add(m, _("Open project…\tCtrl+O"), act, "open");
    SxMenu *rm = sx_menu_new(M.a);
    const char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    for (int i = 0; i < M.n_recent; i++) {
        if (access(M.recent[i], F_OK) != 0)
            continue;
        const char *b = strrchr(M.recent[i], '/');
        char dir[PATH_MAX], l[PATH_MAX + 300];
        snprintf(dir, sizeof dir, "%.*s", b ? (int) (b - M.recent[i]) : 0, M.recent[i]);
        if (hl > 1 && !strncmp(dir, home, hl) && (dir[hl] == '/' || !dir[hl]))
            snprintf(l, sizeof l, "%.250s\t~%s", b ? b + 1 : M.recent[i], dir + hl);
        else
            snprintf(l, sizeof l, "%.250s\t%s", b ? b + 1 : M.recent[i], dir);
        sx_menu_add(rm, l, act_recent, (void *) (intptr_t) i);
        if (!idle)
            sx_menu_disable(rm, sx_menu_count(rm) - 1);
    }
    if (sx_menu_count(rm)) {
        sx_menu_add_sub(m, _("Open recent"), rm);
    } else {
        sx_menu_free(rm);
        sx_menu_add(m, _("Open recent"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add(m, _("Open from elsewhere…"), act, "elsewhere");
    if (!idle) {
        sx_menu_disable(m, 0), sx_menu_disable(m, 1);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Rename…"), act, "rename");
    if (M.start || !idle)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Import from disk…"), act, "import");
    if (M.start)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Open its folder"), act, "folder");
    if (M.start || !M.made)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Export…\tCtrl+E"), act, "export");
    if (M.start || M.tab != 1)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Close project\tCtrl+W"), act, "close");
    if (M.start || !idle)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Quit\tCtrl+Q"), act, "quit");
    return m;
}

static SxMenu *menu_edit(SxWidget *w, void *d)
{
    (void) w, (void) d;
    SxMenu *m = sx_menu_new(M.a);
    static const char *const ITEMS[][2] = {
        { N_("Undo\tCtrl+Z"), "undo" }, { N_("Redo\tCtrl+Shift+Z"), "redo" }, { "", "" },
        { N_("Cut every row at the playhead\tS"), "cut" }, { N_("Cut the chosen clip's row\tShift+S"), "cut-row" },
        { N_("Copy\tCtrl+C"), "copy" }, { N_("Paste\tCtrl+V"), "paste" }, { N_("Delete\tDelete"), "delete" }, { "", "" },
        { N_("Louder (the chosen sound)\t↑"), "louder" }, { N_("Quieter\t↓"), "quieter" },
    };
    int on = !M.start && M.tab == 1;
    for (size_t i = 0; i < sizeof ITEMS / sizeof ITEMS[0]; i++) {
        if (!*ITEMS[i][1]) {
            sx_menu_add_separator(m);
            continue;
        }
        sx_menu_add(m, _(ITEMS[i][0]), act, (void *) ITEMS[i][1]);
        if (!on)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    sx_menu_add_check(m, _("Razor\tC"), on && edit_razor_on(), act, "razor");
    if (!on)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    return m;
}

static SxMenu *menu_view(SxWidget *w, void *d)
{
    (void) w, (void) d;
    SxMenu *m = sx_menu_new(M.a);
    sx_menu_add_check(m, _("Record"), !M.start && M.tab == 0, act, "record");
    if (M.start)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_check(m, _("Edit"), !M.start && M.tab == 1, act, "edit");
    if (M.start || M.state != S_IDLE)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_separator(m);
    static const char *const ITEMS[][2] = {
        { N_("Zoom in\t+"), "zoom-in" }, { N_("Zoom out\t−"), "zoom-out" },
        { N_("Reset view"), "reset-view" }, { N_("Play / Stop\tSpace"), "play" },
    };
    int on = !M.start && M.tab == 1;
    for (size_t i = 0; i < sizeof ITEMS / sizeof ITEMS[0]; i++) {
        sx_menu_add(m, _(ITEMS[i][0]), act, (void *) ITEMS[i][1]);
        if (!on)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    return m;
}

static Atom atom_mark(Display *d)
{
    return XInternAtom(d, "_SLYNXMEDIA", False);
}

static Atom atom_do(Display *d)
{
    return XInternAtom(d, "_SLYNXMEDIA_DO", False);
}

static void on_xev(SxWindow *w, XEvent *ev, void *data)
{
    (void) w, (void) data;
    if (ev->type == ClientMessage && ev->xclient.message_type == atom_do(M.a->dpy))
        command((int) ev->xclient.data.l[0]);
}

/* --record: as soon as the encoder is known and the sound's devices are */
static void maybe_auto(void)
{
    if (!M.auto_record || !M.probed || M.state != S_IDLE)
        return;
    if (M.sound_ok && sx_check_get(M.chk[SRC_SCREEN]) && !*meter_device(SRC_SCREEN))
        return;                         /* the sound server hasn't said yet */
    M.auto_record = 0;
    command(CMD_RECORD);
}

static void auto_late(SxApp *a, void *d)
{
    (void) a, (void) d;
    if (M.auto_record && M.probed && M.state == S_IDLE) {   /* the sound server never said: without it */
        M.auto_record = 0;
        command(CMD_RECORD);
    }
}

/* the open slynxmedia (its window has _SLYNXMEDIA): told cmd; 0: there is none */
static int tell_running(int cmd)
{
    Display *d = XOpenDisplay(NULL);
    if (!d)
        return 0;
    Atom mark = atom_mark(d);
    Window found = None, r, p, *kids = NULL;
    unsigned n = 0;
    /* the top windows, and one level down (a window manager's frames hold the programs' windows) */
    if (XQueryTree(d, DefaultRootWindow(d), &r, &p, &kids, &n)) {
        for (unsigned i = 0; i < n && !found; i++) {
            Window cand[64];
            int nc = 0;
            cand[nc++] = kids[i];
            Window r2, p2, *sub = NULL;
            unsigned ns = 0;
            if (XQueryTree(d, kids[i], &r2, &p2, &sub, &ns)) {
                for (unsigned k = 0; k < ns && nc < 64; k++)
                    cand[nc++] = sub[k];
                if (sub)
                    XFree(sub);
            }
            for (int k = 0; k < nc && !found; k++) {
                Atom type;
                int format;
                unsigned long len, after;
                unsigned char *data = NULL;
                if (XGetWindowProperty(d, cand[k], mark, 0, 1, False, XA_CARDINAL, &type, &format, &len, &after,
                                       &data) == Success && data && len) {
                    pid_t pid = (pid_t) *(unsigned long *) data;
                    if (pid > 0 && kill(pid, 0) == 0)
                        found = cand[k];
                }
                if (data)
                    XFree(data);
            }
        }
        if (kids)
            XFree(kids);
    }
    if (found) {
        XEvent e = { 0 };
        e.xclient.type = ClientMessage;
        e.xclient.window = found;
        e.xclient.message_type = atom_do(d);
        e.xclient.format = 32;
        e.xclient.data.l[0] = cmd;
        XSendEvent(d, found, False, NoEventMask, &e);
        XFlush(d);
    }
    XCloseDisplay(d);
    return found != None;
}

static void probe_done(void *data)
{
    (void) data;
    M.probed = 1;
    if (M.sound_ok)                     /* else the note about the sound server stays */
        say("");
    update();
    maybe_auto();
}

/* ---- the window ---- */
static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int wof(SxWidget *wd)
{
    int bw, bh;
    sx_widget_size(wd, &bw, &bh);
    return bw;
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), gap = pad / 2, ch = sx_control_height(a), bw, bh;
    int lw = 0;
    SxWidget *labs[] = { M.lab_pic, M.lab_cam, M.lab_sound, M.lab_proj };
    for (int i = 0; i < 4; i++)
        lw = wof(labs[i]) > lw ? wof(labs[i]) : lw;
    int fx = pad + lw + pad, right = w->w - pad;
    int sh;
    sx_widget_size(M.status, &bw, &sh);
    int mbw, mbh;                       /* the menu bar on top, the tabs under it */
    sx_widget_size(M.menubar, &mbw, &mbh);
    sx_widget_place(M.menubar, 0, 0, w->w, mbh);
    int tbw, tbh, t0 = mbh + pad / 2;
    sx_widget_size(M.tabs, &tbw, &tbh);
    sx_widget_place(M.tabs, pad, t0, w->w - 2 * pad, tbh);
    /* from the bottom up: status, project, record, two sound rows, picture; the preview gets the rest */
    int y = w->h - pad - sh;
    sx_widget_place(M.status, pad, y, w->w - 2 * pad, sh);
    if (M.start) {                      /* New project on the left, the projects on the right */
        int top = t0 + pad, lw0 = sx_px(a, 320), rx0 = pad + lw0 + 2 * pad, rw0 = w->w - pad - rx0;
        int yy = top;
        sx_widget_size(M.st_lab_new, &bw, &bh);
        sx_widget_place(M.st_lab_new, pad, yy, lw0, bh);
        yy += bh + gap;
        sx_widget_place(M.st_name, pad, yy, lw0, ch);
        yy += ch + gap;
        int cw0 = wof(M.st_create);
        sx_widget_place(M.st_create, pad + lw0 - cw0, yy, cw0, ch);
        yy += ch + pad;
        int nh = M.st_note->cls->height_for ? M.st_note->cls->height_for(M.st_note, lw0) : ch;
        sx_widget_place(M.st_note, pad, yy, lw0, nh);
        sx_widget_size(M.st_lab_list, &bw, &bh);
        sx_widget_place(M.st_lab_list, rx0, top, rw0, bh);
        int ly = top + bh + gap, by = y - gap - ch, lh = by - gap - ly;
        sx_widget_place(M.st_list, rx0, ly, rw0, lh > ch ? lh : ch);
        int ow = wof(M.st_open), ew = wof(M.st_else);
        sx_widget_place(M.st_open, rx0 + rw0 - ow, by, ow, ch);
        sx_widget_place(M.st_else, rx0 + rw0 - ow - gap - ew, by, ew, ch);
        return;
    }
    if (M.tab == 1) {                   /* Edit: all of it but the status line */
        int ty = t0 + tbh + pad;
        edit_layout(pad, ty, w->w - 2 * pad, y - gap - ty);
        return;
    }
    y -= gap + ch;
    int py = y;
    y -= pad + ch;
    int ry = y;
    y -= pad + ch;
    int s2 = y;
    y -= gap + ch;
    int s1 = y;
    y -= pad + ch;
    int camy = y;
    y -= gap + ch;
    int picy = y;
    int top = t0 + tbh + pad, pvh = picy - pad - top;
    sx_widget_place(&M.pv->base, pad, top, w->w - 2 * pad, pvh > 40 ? pvh : 40);

    /* picture */
    sx_widget_size(M.lab_pic, &bw, &bh);
    sx_widget_place(M.lab_pic, pad, picy + (ch - bh) / 2, bw, bh);
    int x = fx;
    for (int i = 0; i < N_P; i++) {
        int b = wof(M.pic[i]);
        sx_widget_place(M.pic[i], x, picy, b, ch);
        x += b + (i == N_P - 1 ? pad : gap / 2);
    }
    sx_widget_size(M.area, &bw, &bh);
    int aw = right - x;
    sx_widget_place(M.area, x, picy + (ch - bh) / 2, aw > 0 ? aw : 0, bh);

    /* camera: on, which, the corner, the size */
    sx_widget_size(M.lab_cam, &bw, &bh);
    sx_widget_place(M.lab_cam, pad, camy + (ch - bh) / 2, bw, bh);
    sx_widget_size(M.chk_cam, &bw, &bh);
    sx_widget_place(M.chk_cam, fx, camy + (ch - bh) / 2, bw, bh);
    x = fx + bw + pad;
    int dw = wof(M.cam_dev);
    if (dw < sx_px(a, 200))
        dw = sx_px(a, 200);
    sx_widget_place(M.cam_dev, x, camy, dw, ch);
    x += dw + pad;
    for (int i = 0; i < N_CORNERS; i++) {
        int b = wof(M.b_corner[i]);
        sx_widget_place(M.b_corner[i], x, camy, b, ch);
        x += b + (i == N_CORNERS - 1 ? pad : gap / 2);
    }
    for (int i = 0; i < 3; i++) {
        int b = wof(M.b_size[i]);
        sx_widget_place(M.b_size[i], x, camy, b, ch);
        x += b + gap / 2;
    }

    /* sound */
    sx_widget_size(M.lab_sound, &bw, &bh);
    sx_widget_place(M.lab_sound, pad, s1 + (ch - bh) / 2, bw, bh);
    int cw = 0;
    for (int s = 0; s < N_SRC; s++)
        cw = wof(M.chk[s]) > cw ? wof(M.chk[s]) : cw;
    int pw0 = wof(M.prog) > sx_px(a, 180) ? wof(M.prog) : sx_px(a, 180);
    if (pw0 > sx_px(a, 260))
        pw0 = sx_px(a, 260);
    sx_widget_place(M.prog, fx + cw + pad, s1, pw0, ch);
    int vw = sx_px(a, 220), mx = fx + cw + pad + pw0 + pad, mw = right - vw - pad - mx;
    int rows[N_SRC] = { s1, s2 };
    for (int s = 0; s < N_SRC; s++) {
        sx_widget_size(M.chk[s], &bw, &bh);
        sx_widget_place(M.chk[s], fx, rows[s] + (ch - bh) / 2, bw, bh);
        int mh = sx_px(a, 10);
        sx_widget_place(&M.meter[s]->base, mx, rows[s] + (ch - mh) / 2, mw > 20 ? mw : 20, mh);
        sx_widget_place(M.vol[s], right - vw, rows[s], vw, ch);
    }

    /* record, pause, the clock: in the middle */
    int rw = wof(M.b_rec), pw = wof(M.b_pause), clw;
    sx_widget_size(M.clock, &clw, &bh);
    /* Save the last … s only shows while nothing records, the clock only while it does: one place */
    int sw = M.b_save->visible ? wof(M.b_save) : 0, third = sw ? sw : clw, vw0 = wof(M.b_preview);
    int all = vw0 + pad + rw + gap + pw + pad + third, rx = (w->w - all) / 2;
    sx_widget_place(M.b_preview, rx, ry, vw0, ch);    /* ▶ Preview, then Record: look first */
    rx += vw0 + pad;
    sx_widget_place(M.b_rec, rx, ry, rw, ch);
    sx_widget_place(M.b_pause, rx + rw + gap, ry, pw, ch);
    sx_widget_place(M.clock, rx + rw + gap + pw + pad, ry + (ch - bh) / 2, clw, bh);
    if (sw)
        sx_widget_place(M.b_save, rx + rw + gap + pw + pad, ry, sw, ch);

    /* the project */
    sx_widget_size(M.lab_proj, &bw, &bh);
    sx_widget_place(M.lab_proj, pad, py + (ch - bh) / 2, bw, bh);
    sx_widget_size(M.proj, &bw, &bh);
    int nw = right - fx;
    sx_widget_place(M.proj, fx, py + (ch - bh) / 2, nw > 0 ? nw : 0, bh);
}

static void closing_answer(int button, void *data)
{
    (void) data;
    if (button != 1)
        return;
    M.close_after = 1;
    on_record(NULL, NULL);              /* stop: saved, then the window closes */
}

static void on_close(SxWindow *w, void *d)
{
    (void) d;
    if (M.state == S_IDLE) {
        sx_window_close(w);
        return;
    }
    if (M.state == S_JOINING || M.stopping) {
        M.close_after = 1;
        return;
    }
    const char *b[] = { _("Cancel"), _("Stop and close") };
    sx_ask(M.a, M.win, _("slynxmedia"), _("It's still recording. Stop and save it, then close?"), b, 2, closing_answer,
           NULL);
}

static void gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    M.a->quit = 1;
}

/* slynxsys → Programs → slynxmedia saved: a project not made yet goes into the new folder */
static void settings_saved(SxApp *app, const char *prog, void *data)
{
    (void) app, (void) data;
    if (strcmp(prog, "media"))
        return;
    if (!M.made)
        projects_dir(M.dir, sizeof M.dir);
    update();                           /* the replay buffer on or off, its seconds */
}

/* SIGTERM, SIGHUP (the session ends), SIGINT: out of the main loop, ffmpeg stopped properly after it */
static volatile sig_atomic_t QUIT;
static void on_quit_signal(int sig)
{
    (void) sig;
    QUIT = 1;
    if (M.a)
        M.a->quit = 1;
}

static void defaults_changed(void *data)
{
    (void) data;
    update();
    maybe_auto();
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynxmedia            record the screen, its sound and the microphone into projects\n"
               "       slynxmedia --record   start or stop a recording (slynxmedia opens if it isn't)\n"
               "       slynxmedia --pause    pause it, or go on\n"
               "       slynxmedia --replay   save the replay buffer's last seconds\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--pause"))
        return tell_running(CMD_PAUSE) ? 0 : 1;
    if (argc > 1 && !strcmp(argv[1], "--replay"))
        return tell_running(CMD_REPLAY) ? 0 : 1;
    if (argc > 1 && !strcmp(argv[1], "--record")) {
        if (tell_running(CMD_RECORD))
            return 0;
        M.auto_record = 1;              /* none open: this one records once it's ready */
    }
    M.a = sx_open();
    if (!M.a)
        return 1;
    SxApp *a = M.a;
    /* big, the preview wants room: like slynxsys (70 % of the monitor it opens on wide, 60 % high),
     * at least 1100 × 800, never more than 90 % (sizes at scale 1: sx_window_new scales them) */
    int mx, my, mw, mh;
    double sc = a->scale > 0 ? a->scale : 1;
    sx_pointer_monitor(a, &mx, &my, &mw, &mh);
    (void) mx, (void) my;
    int ww = (int) (mw * 0.7 / sc), wh = (int) (mh * 0.6 / sc);
    if (ww < 1100)
        ww = 1100;
    if (wh < 800)
        wh = 800;
    if (ww > (int) (mw * 0.9 / sc))
        ww = (int) (mw * 0.9 / sc);
    if (wh > (int) (mh * 0.9 / sc))
        wh = (int) (mh * 0.9 / sc);
    M.win = sx_window_new(a, _("slynxmedia"), ww, wh, 620, 480, paint, NULL, NULL);
    if (!M.win)
        return 1;
    sx_window_main(M.win);
    M.win->on_destroy = gone;
    M.win->on_close = on_close;
    M.win->on_xevent = on_xev;
    unsigned long me = (unsigned long) getpid();   /* how --record finds this one */
    XChangeProperty(a->dpy, M.win->win, atom_mark(a->dpy), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &me, 1);
    media_tray_init(a, M.win, tray_click);
    projects_dir(M.dir, sizeof M.dir);

    M.pv = calloc(1, sizeof *M.pv);
    M.pv->base.cls = &PREVIEW;
    M.pv->base.visible = 1;
    sx_window_add(M.win, &M.pv->base);
    M.preview = sx_setting_bool("media", "preview", 0);       /* quiet as it comes */
    M.b_preview = sx_button_new(M.win, _("■ Preview"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_preview, on_preview, NULL);
    show_preview_button();

    M.lab_pic = sx_label_new(M.win, _("Picture"), SX_LABEL_NORMAL);
    static const char *const PIC[N_P] = { N_("Off"), N_("Screen"), N_("Window…"), N_("Region…") };
    for (int i = 0; i < N_P; i++) {
        M.pic[i] = sx_button_new(M.win, _(PIC[i]), SX_BUTTON_NORMAL);
        sx_widget_on_change(M.pic[i], on_pic, (void *) (intptr_t) i);
    }
    sx_widget_tip(M.pic[P_SCREEN], _("The whole screen"));
    sx_widget_tip(M.pic[P_WINDOW], _("Click the window to record (where it is now)"));
    sx_widget_tip(M.pic[P_REGION], _("Drag a frame around what to record"));
    M.area = sx_label_new(M.win, "", SX_LABEL_DIM);

    M.lab_cam = sx_label_new(M.win, _("Camera"), SX_LABEL_NORMAL);
    M.chk_cam = sx_check_new(M.win, _("On"), 0);  /* off, always: nothing films unless it's ticked */
    sx_widget_on_change(M.chk_cam, on_cam, NULL);
    M.n_cams = cam_list(M.cams, 8);
    const char *want = sx_setting_get("media", "camera");
    for (int i = 0; i < M.n_cams; i++) {
        M.cam_names[i] = M.cams[i].name;
        if (want && !strcmp(want, M.cams[i].dev))
            M.cam = i;
    }
    static const char *none[1];
    none[0] = _("No camera");
    M.cam_dev = sx_dropdown_new(M.win, M.n_cams ? M.cam_names : none, M.n_cams ? M.n_cams : 1, M.cam);
    sx_widget_on_change(M.cam_dev, on_cam_dev, NULL);
    static const char *const CORNER[N_CORNERS] = { "◰", "◳", "◱", "◲" },
                             *const CORNER_TIP[N_CORNERS] = { N_("Top left"), N_("Top right"), N_("Bottom left"),
                                                              N_("Bottom right") };
    for (int i = 0; i < N_CORNERS; i++) {
        M.b_corner[i] = sx_button_new(M.win, CORNER[i], SX_BUTTON_NORMAL);
        sx_widget_tip(M.b_corner[i], _(CORNER_TIP[i]));
        sx_widget_on_change(M.b_corner[i], on_corner, (void *) (intptr_t) i);
    }
    static const char *const SIZE[3] = { "S", "M", "L" },
                             *const SIZE_TIP[3] = { N_("Small"), N_("Medium"), N_("Large") };
    for (int i = 0; i < 3; i++) {
        M.b_size[i] = sx_button_new(M.win, SIZE[i], SX_BUTTON_NORMAL);
        sx_widget_tip(M.b_size[i], _(SIZE_TIP[i]));
        sx_widget_on_change(M.b_size[i], on_size, (void *) (intptr_t) i);
    }
    M.corner = sx_setting_int("media", "cam-corner", CORNER_BR, 0, N_CORNERS - 1);
    M.size_i = sx_setting_int("media", "cam-size", 1, 0, 2);
    show_cam_buttons();

    M.lab_sound = sx_label_new(M.win, _("Sound"), SX_LABEL_NORMAL);
    static const char *const SRC[N_SRC] = { N_("Screen sound"), N_("Microphone") };
    static const char *const VOL[N_SRC] = { "volume-screen", "volume-mic" };
    for (int s = 0; s < N_SRC; s++) {
        M.chk[s] = sx_check_new(M.win, _(SRC[s]), s == SRC_SCREEN);    /* the microphone: off, always */
        sx_widget_on_change(M.chk[s], on_check, (void *) (intptr_t) s);
        M.meter[s] = calloc(1, sizeof *M.meter[s]);
        M.meter[s]->base.cls = &METER;
        M.meter[s]->base.visible = 1;
        M.meter[s]->src = s;
        sx_window_add(M.win, &M.meter[s]->base);
        M.vol[s] = sx_slider_new(M.win, 0, 200, sx_setting_int("media", VOL[s], 100, 0, 200), "%");
        sx_widget_on_change(M.vol[s], on_vol, (void *) (intptr_t) s);
    }
    sx_widget_tip(M.chk[SRC_SCREEN], _("What you hear: games, videos, the browser"));
    M.prog = sx_dropdown_new(M.win, NULL, 0, 0);
    sx_widget_tip(M.prog, _("Everything you hear, or one program's sound only"));
    sx_widget_on_change(M.prog, on_prog, NULL);

    M.b_rec = sx_button_new(M.win, _("● Record"), SX_BUTTON_ACCENT);
    sx_widget_on_change(M.b_rec, on_record, NULL);
    M.b_pause = sx_button_new(M.win, _("Resume"), SX_BUTTON_NORMAL);    /* the wider of its two texts */
    sx_widget_on_change(M.b_pause, on_pause, NULL);
    M.b_save = sx_button_new(M.win, _("Save the last 600 s"), SX_BUTTON_NORMAL);   /* its widest */
    sx_widget_on_change(M.b_save, on_save, NULL);
    M.replay_timer = -1;
    M.clock = sx_label_new(M.win, "00:00:00", SX_LABEL_HEADING);

    M.lab_proj = sx_label_new(M.win, _("Project"), SX_LABEL_NORMAL);
    M.proj = sx_label_new(M.win, "", SX_LABEL_BOLD);
    M.status = sx_label_new(M.win, "", SX_LABEL_DIM);
    /* the menu bar; the start: New project, the projects */
    M.menubar = sx_menubar_new(M.win);
    sx_menubar_add(M.menubar, N_("Project"), menu_project, NULL);
    sx_menubar_add(M.menubar, N_("Edit"), menu_edit, NULL);
    sx_menubar_add(M.menubar, N_("View"), menu_view, NULL);
    M.st_lab_new = sx_label_new(M.win, _("New project"), SX_LABEL_HEADING);
    M.st_name = sx_entry_new(M.win, "", _("its name"));
    sx_widget_on_change(M.st_name, on_create, NULL);   /* Enter */
    M.st_create = sx_button_new(M.win, _("Create"), SX_BUTTON_ACCENT);
    sx_widget_on_change(M.st_create, on_create, NULL);
    M.st_note = sx_para_new(M.win, _("Nothing to save by hand: the recordings land in the project's folder, "
                                     "every change in the editor is kept at once."), SX_LABEL_DIM);
    M.st_lab_list = sx_label_new(M.win, _("Projects"), SX_LABEL_HEADING);
    M.st_list = sx_list_new(M.win, NULL, 0, -1);
    static const char *const HEADS[] = { N_("Name"), N_("Changed"), N_("Recordings"), N_("Length") };
    static const char *heads[4];
    for (int i = 0; i < 4; i++)
        heads[i] = _(HEADS[i]);
    sx_list_headers(M.st_list, heads, 4);
    sx_list_on_activate(M.st_list, on_pj_activate, NULL);
    M.st_open = sx_button_new(M.win, _("Open"), SX_BUTTON_ACCENT);
    sx_widget_on_change(M.st_open, on_pj_open, NULL);
    M.st_else = sx_button_new(M.win, _("Elsewhere…"), SX_BUTTON_NORMAL);
    sx_widget_tip(M.st_else, _("A project in another folder (millerSX chooses)"));
    sx_widget_on_change(M.st_else, on_elsewhere, NULL);
    recent_load();
    static const char *const TABS[] = { N_("Record"), N_("Edit") };
    M.tabs = sx_tabs_new(M.win, TABS, 2, 0);
    sx_widget_on_change(M.tabs, on_tab, NULL);
    edit_init(a, M.win);
    M.win->on_key = on_key;

    M.sound_ok = meter_init(a);
    meter_on_change(defaults_changed, NULL);
    meter_on_programs(fill_programs, NULL);
    fill_programs(NULL);
    signal(SIGPIPE, SIG_IGN);           /* ffmpeg gone while its pipe is written: an error, not the end */
    struct sigaction qa = { .sa_handler = on_quit_signal };    /* no SA_RESTART: the wait ends at once */
    sigaction(SIGTERM, &qa, NULL);
    sigaction(SIGHUP, &qa, NULL);
    sigaction(SIGINT, &qa, NULL);
    a->on_settings = settings_saved;
    if (!M.sound_ok)
        say(_("No sound server (PipeWire or PulseAudio): only the picture can be recorded."));
    else
        say(_("Looking for the video encoder…"));
    rec_probe(a, probe_done, NULL);

    M.win->layout = layout;
    set_mode(P_SCREEN);
    if (M.auto_record)                  /* --record: no start, a new project at once */
        start_show(0);
    else
        start_show(1);
    sx_window_relayout(M.win);
    sx_after(a, 50, tick, NULL);
    sx_after(a, 200, preview_tick, NULL);
    if (M.auto_record)
        sx_after(a, 4000, auto_late, NULL);
    sx_main(a);
    rec_abort();                        /* never ffmpeg left recording alone */
    cam_feed_stop();
    return 0;
}
