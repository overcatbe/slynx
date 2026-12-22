/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A monitor plugged in or out while slynx runs: 1.5 s after the last word from X (a monitor blinks on and
 * off a few times while it's plugged), one xrandr line sets them all.
 *   plugged in: as ~/.config/slynx/screen kept it (slynxsys → Appearance → Screen); one it doesn't know, or
 *     one without the kept mode (another monitor on that plug), at its own size, right of the others; one
 *     kept off stays off.
 *   pulled out: off, while another one is on (a DisplayPort monitor switched off looks pulled out: the
 *     last one stays as it is).
 * X sends the same word when a monitor is only switched on or off (xrandr, the Screen page): SEEN, the ones
 * plugged in before, tells them apart, and those are left alone.
 * Then X tells slynx-wm the screen changed, and the windows move as with any change of the monitors. */
#include "plug.h"
#include "slynx.h"
#include <X11/extensions/Xrandr.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static Display *D;
static int RR_EV;
static struct timespec DUE;
static int PENDING;

#define MAX_SEEN 32
typedef struct {
    char name[MAX_SEEN][64];
    int n;
} Names;
static Names SEEN;                      /* the outputs with a monitor in them, by name */

static int has(const Names *l, const char *name)
{
    for (int i = 0; i < l->n; i++)
        if (!strcmp(l->name[i], name))
            return 1;
    return 0;
}

static void add(Names *l, const char *name)
{
    if (l->n < MAX_SEEN)
        snprintf(l->name[l->n++], sizeof l->name[0], "%s", name);
}

static long ms_left(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (DUE.tv_sec - now.tv_sec) * 1000 + (DUE.tv_nsec - now.tv_nsec) / 1000000;
}

void plug_start(Display *d, int rr_event)
{
    D = d;
    RR_EV = rr_event;
    if (!RR_EV)
        return;
    XRRSelectInput(D, DefaultRootWindow(D), RRScreenChangeNotifyMask | RROutputChangeNotifyMask);
    XRRScreenResources *r = XRRGetScreenResourcesCurrent(D, DefaultRootWindow(D));
    for (int i = 0; r && i < r->noutput; i++) {     /* plugged in already */
        XRROutputInfo *o = XRRGetOutputInfo(D, r, r->outputs[i]);
        if (o && o->connection == RR_Connected)
            add(&SEEN, o->name);
        if (o)
            XRRFreeOutputInfo(o);
    }
    if (r)
        XRRFreeScreenResources(r);
}

int plug_event(const XEvent *ev)
{
    if (!RR_EV || ev->type != RR_EV + RRNotify || ((const XRRNotifyEvent *) ev)->subtype != RRNotify_OutputChange)
        return 0;
    clock_gettime(CLOCK_MONOTONIC, &DUE);
    DUE.tv_sec += 1;
    DUE.tv_nsec += 500000000L;
    if (DUE.tv_nsec >= 1000000000L) {
        DUE.tv_sec++;
        DUE.tv_nsec -= 1000000000L;
    }
    PENDING = 1;
    return 1;
}

int plug_timeout_ms(void)
{
    if (!PENDING)
        return -1;
    long left = ms_left();
    return left > 0 ? (int) left : 0;
}

static int safe(const char *s)
{
    for (; *s; s++)
        if (!isalnum((unsigned char) *s) && !strchr(" -_.", *s))
            return 0;
    return 1;
}

/* what ~/.config/slynx/screen says for this monitor: " --mode … --pos …" or " --off"; "" when nothing */
static void kept(const char *name, char *out, size_t n)
{
    out[0] = 0;
    char path[1100], line[1200];
    sx_config_path("slynx/screen", path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "xrandr ", 7) || !safe(line))
            continue;
        char key[96];
        snprintf(key, sizeof key, " --output %s ", name);
        char *p = strstr(line, key);
        if (!p)
            continue;
        p += strlen(key) - 1;
        char *end = strstr(p, " --output ");
        if (end)
            *end = 0;
        snprintf(out, n, "%s", p);
    }
    fclose(f);
}

/* the monitor has the mode KEPT asks for (" --mode 1920x1080 …"): xrandr refuses the whole line otherwise */
static int has_mode(const XRRScreenResources *r, const XRROutputInfo *o, const char *k)
{
    char want[64];
    const char *p = strstr(k, "--mode ");
    if (!p || sscanf(p, "--mode %63s", want) != 1)
        return 0;
    for (int i = 0; i < o->nmode; i++)
        for (int j = 0; j < r->nmode; j++)
            if (r->modes[j].id == o->modes[i] && !strcmp(r->modes[j].name, want))
                return 1;
    return 0;
}

void plug_tick(void)
{
    if (!PENDING || ms_left() > 0)
        return;
    PENDING = 0;
    Window root = DefaultRootWindow(D);
    XRRScreenResources *r = XRRGetScreenResourcesCurrent(D, root);
    if (!r)
        return;
    char cmd[2048] = "xrandr", right_of[64] = "", one[600];
    int on = 0, any = 0, right = -1;
    Names now = { .n = 0 };
    for (int i = 0; i < r->noutput; i++) {      /* the ones on now, and the rightmost of them */
        XRROutputInfo *o = XRRGetOutputInfo(D, r, r->outputs[i]);
        if (!o)
            continue;
        if (o->crtc && o->connection == RR_Connected) {
            on++;
            XRRCrtcInfo *c = XRRGetCrtcInfo(D, r, o->crtc);
            if (c && c->mode && (int) (c->x + c->width) > right && safe(o->name)) {
                right = (int) (c->x + c->width);
                snprintf(right_of, sizeof right_of, "%s", o->name);
            }
            if (c)
                XRRFreeCrtcInfo(c);
        }
        XRRFreeOutputInfo(o);
    }
    for (int i = 0; i < r->noutput; i++) {
        XRROutputInfo *o = XRRGetOutputInfo(D, r, r->outputs[i]);
        if (!o)
            continue;
        one[0] = 0;
        int seen = has(&SEEN, o->name), in = o->connection == RR_Connected;
        if (in && !seen && !o->crtc && !o->nmode)
            ;                                   /* its modes aren't read yet: new at X's next word */
        else if (in || (seen && o->crtc && !on))    /* pulled out, but the last one on: once another is on */
            add(&now, o->name);
        if (!safe(o->name) || strlen(o->name) > 60)
            ;
        else if (in && !seen && !o->crtc && o->nmode > 0) {     /* plugged in */
            char k[512];
            kept(o->name, k, sizeof k);
            if (strstr(k, "--off"))
                ;                               /* kept off: stays off */
            else if (has_mode(r, o, k))
                snprintf(one, sizeof one, " --output %s%s", o->name, k);
            else {
                if (*right_of)
                    snprintf(one, sizeof one, " --output %s --auto --right-of %s", o->name, right_of);
                else
                    snprintf(one, sizeof one, " --output %s --auto", o->name);
                snprintf(right_of, sizeof right_of, "%s", o->name);     /* two at once (a dock): the next one right of this */
            }
        } else if (!in && seen && o->crtc && on > 0)            /* pulled out, another one is on */
            snprintf(one, sizeof one, " --output %s --off", o->name);
        if (*one && strlen(cmd) + strlen(one) < sizeof cmd) {
            strcat(cmd, one);
            any = 1;
        }
        XRRFreeOutputInfo(o);
    }
    XRRFreeScreenResources(r);
    SEEN = now;
    if (any)
        sx_spawn_sh(cmd, NULL);
}
