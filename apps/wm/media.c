/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The laptop's sound keys: volume up, down, mute, microphone on/off ("my TUF hw
 * buttons are not working"). No library and nothing per model: the kernel (asus-wmi, thinkpad_acpi,
 * dell-wmi, hid-…) already turns every maker's keys into the same key codes, and X names them
 * XF86AudioRaiseVolume and so on. Every desktop just listens for those names; so do we.
 *
 * PipeWire does the sound (wpctl, as slynxcontrol reads it). The work runs in a child of ours, so a
 * PipeWire that hangs never holds the window manager; the child writes the new state into a pipe,
 * and a small box at the bottom of the screen shows it for a moment ("Volume 65 %", "Microphone
 * off"). Up and down also switch muting off, and never go above 100 %. The touchpad key switches it
 * (xinput). Screen brightness is slynx-power's (elogind lets it, no root); it sends _SLYNX_OSD to
 * the root window and the box shows that too. The keyboard light, the fan profile and airplane
 * mode never come here: the kernel does those itself (asus-wmi, rfkill). */
#define _GNU_SOURCE
#include "media.h"
#include <X11/XF86keysym.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static SxApp *A;
static int PIPE_R = -1, PIPE_W = -1;
static Window OSD;
static SxCanvas CV;
static struct timespec SHOWN;           /* when the box went up; it goes after SHOW_MS */
static int UP;
#define SHOW_MS 1500

enum { K_UP, K_DOWN, K_MUTE, K_MIC, K_PAD, K_PAD_ON, K_PAD_OFF, N_KEYS };
static const KeySym KEYS[N_KEYS] = { XF86XK_AudioRaiseVolume, XF86XK_AudioLowerVolume, XF86XK_AudioMute,
                                     XF86XK_AudioMicMute, XF86XK_TouchpadToggle, XF86XK_TouchpadOn,
                                     XF86XK_TouchpadOff };
static Atom OSD_ATOM;                   /* _SLYNX_OSD: slynx-power's brightness keys, shown here */

void media_start(SxApp *app)
{
    A = app;
    OSD_ATOM = XInternAtom(A->dpy, "_SLYNX_OSD", False);
    int p[2];
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK) == 0)
        PIPE_R = p[0], PIPE_W = p[1];
    for (int k = 0; k < N_KEYS; k++) {
        KeyCode kc = XKeysymToKeycode(A->dpy, KEYS[k]);
        if (kc)                         /* with any Shift, Ctrl, Caps, Num Lock … held too */
            XGrabKey(A->dpy, kc, AnyModifier, A->root, True, GrabModeAsync, GrabModeAsync);
    }
}

int media_fd(void)
{
    return PIPE_R;
}

/* ---- in the child (programs through sx_run: no shell) ---- */
static int run(const char *const argv[])
{
    return sx_run((char *const *) argv, NULL, NULL, SX_RUN_QUIET, NULL);
}

/* what argv said, its first line, into line; 0 when it said nothing */
static int ask(const char *const argv[], char *line, size_t n)
{
    char *said = NULL;
    *line = 0;
    if (sx_run((char *const *) argv, NULL, NULL, SX_RUN_QUIET, &said) == 0)
        snprintf(line, n, "%.*s", (int) strcspn(said, "\n"), said);
    sx_run_free(said);
    return *line != 0;
}

/* "Volume: 0.60 [MUTED]" → 60, *muted; -1 when wpctl said nothing */
static int read_volume(const char *what, int *muted)
{
    char line[128];
    double v;
    if (!ask((const char *const[]) { "wpctl", "get-volume", what, NULL }, line, sizeof line) ||
        sscanf(line, "Volume: %lf", &v) != 1)
        return -1;
    *muted = strstr(line, "MUTED") != NULL;
    return (int) (v * 100 + 0.5);
}

/* the touchpad (xinput, as slynxsys → Input does it): on, off, or the other way round; 1 if it's on
 * now, -1 when there's none. Only until the next login: what slynxsys saved stays the rule. */
static int touchpad(int key)
{
    char *ids = NULL, line[256], num[16];
    if (sx_run((char *const[]) { "xinput", "list", "--id-only", NULL }, NULL, NULL, SX_RUN_QUIET, &ids) != 0) {
        sx_run_free(ids);
        return -1;
    }
    int found = -1;
    for (const char *pos = ids; found < 0 && sx_next_line(&pos, num, sizeof num);)
        if (atoi(num) > 0 && ask((const char *const[]) { "xinput", "list", "--name-only", num, NULL }, line, sizeof line) &&
            strcasestr(line, "touchpad"))
            found = atoi(num);
    sx_run_free(ids);
    if (found < 0)
        return -1;
    snprintf(num, sizeof num, "%d", found);
    char *props = NULL;
    int on = 1;
    sx_run((char *const[]) { "xinput", "list-props", num, NULL }, NULL, NULL, SX_RUN_QUIET, &props);
    for (const char *pos = props; sx_next_line(&pos, line, sizeof line);)
        if (strstr(line, "Device Enabled")) {
            char *c = strrchr(line, ':');
            on = c ? atoi(c + 1) : 1;
        }
    sx_run_free(props);
    int want = key == K_PAD_ON ? 1 : key == K_PAD_OFF ? 0 : !on;
    run((const char *const[]) { "xinput", want ? "enable" : "disable", num, NULL });
    return want;
}

static void work(int key)
{
    if (key >= K_PAD) {
        int on = touchpad(key);
        char out[16];
        int n = snprintf(out, sizeof out, "t %d 0\n", on);
        if (write(PIPE_W, out, (size_t) n) < 0)
            _exit(1);
        return;
    }
    const char *sink = "@DEFAULT_AUDIO_SINK@", *source = "@DEFAULT_AUDIO_SOURCE@";
    if (key == K_UP || key == K_DOWN) {
        run((const char *const[]) { "wpctl", "set-mute", sink, "0", NULL });
        run((const char *const[]) { "wpctl", "set-volume", "-l", "1.0", sink, key == K_UP ? "5%+" : "5%-", NULL });
    } else if (key == K_MUTE) {
        run((const char *const[]) { "wpctl", "set-mute", sink, "toggle", NULL });
    } else {
        run((const char *const[]) { "wpctl", "set-mute", source, "toggle", NULL });
    }
    int muted = 0, v = read_volume(key == K_MIC ? source : sink, &muted);
    char out[32];
    int n = v < 0 ? snprintf(out, sizeof out, "x\n")        /* no PipeWire answering */
                  : snprintf(out, sizeof out, "%c %d %d\n", key == K_MIC ? 'm' : 'v', v, muted);
    if (write(PIPE_W, out, (size_t) n) < 0)
        _exit(1);
}

int media_key(KeySym ks)
{
    int key = -1;
    for (int k = 0; k < N_KEYS; k++)
        if (ks == KEYS[k])
            key = k;
    if (key < 0)
        return 0;
    if (PIPE_W < 0)
        return 1;
    pid_t p = fork();
    if (p == 0) {
        signal(SIGCHLD, SIG_DFL);       /* we wait for wpctl here (the WM ignores its children) */
        close(PIPE_R);
        work(key);
        _exit(0);
    }
    return 1;
}

/* ---- the box ---- */
static void draw(const char *label, int percent, int show_bar)
{
    SxTheme *t = &A->theme;
    int pad = sx_pt(A, 10.5), fh = sx_font_height(A->font);
    int w = sx_pt(A, 195), h = pad + fh + (show_bar ? sx_pt(A, 7.5) + sx_pt(A, 4.5) : 0) + pad;
    int sw = DisplayWidth(A->dpy, A->screen), sh = DisplayHeight(A->dpy, A->screen);
    int x = (sw - w) / 2, y = sh - h - sh / 8;
    if (!OSD) {
        XSetWindowAttributes wa = { .override_redirect = True, .background_pixel = t->surface.pixel };
        OSD = XCreateWindow(A->dpy, A->root, x, y, (unsigned) w, (unsigned) h, 0, CopyFromParent, InputOutput,
                            CopyFromParent, CWOverrideRedirect | CWBackPixel, &wa);
        XStoreName(A->dpy, OSD, "slynx volume");
    } else {
        XMoveResizeWindow(A->dpy, OSD, x, y, (unsigned) w, (unsigned) h);
    }
    sx_canvas_resize(&CV, A, OSD, w, h);
    sx_fill(&CV, &t->border, 0, 0, w, h);
    int bw = t->border_width > 0 ? sx_line_px(A, t->border_width) : 1;
    sx_fill(&CV, &t->surface, bw, bw, w - 2 * bw, h - 2 * bw);
    sx_text(&CV, A->font, &t->fg, pad, pad, label);
    if (show_bar) {
        char num[16];
        snprintf(num, sizeof num, "%d %%", percent);
        sx_text(&CV, A->font, &t->dim, w - pad - sx_text_width(A, A->font, num), pad, num);
        int by = pad + fh + sx_pt(A, 4.5), bh = sx_pt(A, 7.5), room = w - 2 * pad, r = bh / 2;
        sx_rrect(&CV, &t->bg, pad, by, room, bh, r);
        int fill = room * (percent > 100 ? 100 : percent < 0 ? 0 : percent) / 100;
        if (fill > 0)
            sx_rrect(&CV, &t->accent, pad, by, fill < bh ? bh : fill, bh, r);
    }
    XMapRaised(A->dpy, OSD);
    sx_canvas_show(&CV, OSD);
    XFlush(A->dpy);
    clock_gettime(CLOCK_MONOTONIC, &SHOWN);
    UP = 1;
}

void media_ready(void)
{
    char buf[256];
    ssize_t k = read(PIPE_R, buf, sizeof buf - 1);
    if (k <= 0)
        return;
    buf[k] = 0;
    char *last = NULL;                  /* keys held down: only the newest counts */
    for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n"))
        last = l;
    if (!last)
        return;
    char what;
    int v, muted;
    if (last[0] == 't') {
        sscanf(last, "%c %d", &what, &v);
        if (v >= 0)
            draw(v ? _("Touchpad on") : _("Touchpad off"), 0, 0);
    } else if (last[0] == 'x')
        draw(_("No sound: PipeWire isn't answering"), 0, 0);
    else if (sscanf(last, "%c %d %d", &what, &v, &muted) == 3) {
        if (what == 'm')
            draw(muted ? _("Microphone off") : _("Microphone on"), v, 0);
        else
            draw(muted ? _("Sound off") : _("Volume"), v, !muted);
    }
}

/* slynx-power changed the brightness: data.l[0] 'b', data.l[1] the percent */
int media_message(const XClientMessageEvent *e)
{
    if (e->message_type != OSD_ATOM || !OSD_ATOM)
        return 0;
    if (e->data.l[0] == 'b')
        draw(_("Brightness"), (int) e->data.l[1], 1);
    return 1;
}

static int ms_left(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long ms = (now.tv_sec - SHOWN.tv_sec) * 1000 + (now.tv_nsec - SHOWN.tv_nsec) / 1000000;
    return ms >= SHOW_MS ? 0 : (int) (SHOW_MS - ms);
}

int media_timeout_ms(void)
{
    return UP ? ms_left() : -1;
}

void media_tick(void)
{
    if (UP && ms_left() == 0) {
        XUnmapWindow(A->dpy, OSD);
        XFlush(A->dpy);
        UP = 0;
    }
}

/* the theme changed: drawn anew next time (the colours are read when drawing) */
void media_theme_changed(void)
{
    if (OSD)
        XSetWindowBackground(A->dpy, OSD, A->theme.surface.pixel);
}
