/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A keyboard, mouse or touchpad plugged in while slynx runs (or back after sleep: a USB one is new to X
 * then). X gives it its own defaults: layout "us", the repeat rate 660 / 25, no mouse speed, and from the
 * first key on it names those as the ones in use. So the layout and the repeat rate from before are
 * kept here, and set again shortly after a device came; a new mouse or touchpad gets what
 * ~/.config/slynx/input says. Only the new one: a touchpad switched off by its key stays off, and what
 * xmodmap changed on the other keyboards stays too.
 *
 * The layout in use is _XKB_RULES_NAMES on the root window, which setxkbmap writes. X writes its default
 * there too, right before it tells us of a new keyboard. So a change there waits (SEEN): a new keyboard
 * after it, and it was X's; another change, or nothing for a moment, and it was yours.
 *
 * X tells of a real device before it is attached to the others ("floating"), so its use says nothing yet:
 * a keyboard is what has keys.
 *
 * "slynxsys --new-device" does the setting (setxkbmap and xinput take their time, the windows wait for
 * nothing here). */
#include "devices.h"
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XInput2.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define SETTLE 400                      /* ms after the last word: a dock brings several devices */
#define MAX_NEW 16

static SxApp *A;
static Atom RULES;
typedef struct {
    char part[5][256];                  /* rules, model, layout, variant, options */
} Names;
static Names KEYS, SEEN;                /* the layout in use; one read since, whose it is isn't known yet */
static int PENDING;                     /* there is one in SEEN */
static unsigned DELAY, INTERVAL;        /* the repeat rate as it was before the new keyboard */
static struct {
    int id, keys;                       /* its number; a keyboard */
} NEW[MAX_NEW];                         /* the devices that came */
static int N_NEW, NEW_KEYS;             /* how many; a keyboard among them */
static long DUE;

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

/* what the root window names as the layout: five strings one after the other */
static int names_read(Names *out)
{
    Atom type;
    int format, ok = 0;
    unsigned long n, after;
    unsigned char *p = NULL;
    memset(out, 0, sizeof *out);
    if (XGetWindowProperty(A->dpy, A->root, RULES, 0, 1024, False, XA_STRING, &type, &format, &n, &after, &p) != Success ||
        !p)
        return 0;
    if (type == XA_STRING && format == 8) {     /* Xlib puts a 0 behind the last byte */
        const char *s = (const char *) p, *end = s + n;
        for (int i = 0; i < 5; i++) {
            snprintf(out->part[i], sizeof out->part[i], "%s", s < end ? s : "");
            s += s < end ? strlen(s) + 1 : 0;
        }
        ok = 1;
    }
    XFree(p);
    return ok;
}

/* the layout in use back over X's default: a keyboard gone again at once leaves that there */
static void names_write(void)
{
    unsigned char out[sizeof KEYS];
    int n = 0;
    if (!*KEYS.part[2])
        return;
    for (int i = 0; i < 5; i++) {
        int l = (int) strlen(KEYS.part[i]) + 1;
        memcpy(out + n, KEYS.part[i], (size_t) l);
        n += l;
    }
    XChangeProperty(A->dpy, A->root, RULES, XA_STRING, 8, PropModeReplace, out, n);
}

static void names_changed(void)
{
    Names now;
    if (!names_read(&now))
        return;
    if (!memcmp(&now, PENDING ? &SEEN : &KEYS, sizeof now))
        return;
    if (PENDING)                        /* no keyboard came after that one: it was yours */
        KEYS = SEEN;
    SEEN = now;
    PENDING = 1;
    DUE = now_ms() + SETTLE;
}

/* a device with keys. Gone already: 1 if X wrote a layout for it */
static int has_keys(int id)
{
    int n, keys = 0;
    XIDeviceInfo *d = XIQueryDevice(A->dpy, id, &n);
    if (!d)
        return PENDING;
    for (int i = 0; n > 0 && i < d->num_classes; i++)
        keys |= d->classes[i]->type == XIKeyClass;
    XIFreeDeviceInfo(d);
    return keys;
}

static void device_came(int id)
{
    int keys = has_keys(id);
    if (keys)
        PENDING = 0;                    /* the layout there now is X's */
    if (keys && !NEW_KEYS) {            /* the first key on it makes its rate the one in use: read it now */
        NEW_KEYS = 1;
        if (!XkbGetAutoRepeatRate(A->dpy, XkbUseCoreKbd, &DELAY, &INTERVAL))
            DELAY = INTERVAL = 0;
    }
    if (N_NEW < MAX_NEW) {
        NEW[N_NEW].id = id;
        NEW[N_NEW++].keys = keys;
    }
    DUE = now_ms() + SETTLE;
}

static void device_gone(int id)
{
    for (int i = N_NEW - 1; i >= 0; i--)
        if (NEW[i].id == id)
            NEW[i] = NEW[--N_NEW];
}

void devices_start(SxApp *a)
{
    A = a;
    if (!A->xi_opcode)
        return;
    RULES = XInternAtom(A->dpy, "_XKB_RULES_NAMES", False);
    unsigned char bits[XIMaskLen(XI_LASTEVENT)] = { 0 };
    XISetMask(bits, XI_HierarchyChanged);
    XIEventMask mask = { XIAllDevices, sizeof bits, bits };
    XISelectEvents(A->dpy, A->root, &mask, 1);
    names_read(&KEYS);
}

int devices_event(XEvent *ev)
{
    if (!A || !A->xi_opcode)
        return 0;
    if (ev->type == PropertyNotify && ev->xproperty.window == A->root && ev->xproperty.atom == RULES) {
        names_changed();
        return 0;
    }
    if (ev->type != GenericEvent || ev->xcookie.extension != A->xi_opcode || ev->xcookie.evtype != XI_HierarchyChanged)
        return 0;
    if (!XGetEventData(A->dpy, &ev->xcookie))
        return 1;
    const XIHierarchyEvent *h = ev->xcookie.data;
    for (int i = 0; i < h->num_info; i++) {
        if (h->info[i].flags & XISlaveAdded)    /* only a new one: one switched on again keeps what it had */
            device_came(h->info[i].deviceid);
        else if (h->info[i].flags & XISlaveRemoved)
            device_gone(h->info[i].deviceid);
    }
    XFreeEventData(A->dpy, &ev->xcookie);
    return 1;
}

int devices_timeout_ms(void)
{
    if (!N_NEW && !NEW_KEYS && !PENDING)
        return -1;
    long left = DUE - now_ms();
    return left > 0 ? (int) left : 0;
}

void devices_tick(void)
{
    if (devices_timeout_ms() != 0)
        return;
    if (PENDING)
        KEYS = SEEN;
    PENDING = 0;
    if (NEW_KEYS)
        names_write();
    if (!N_NEW) {
        NEW_KEYS = 0;
        return;
    }
    /* slynxsys --new-device DELAY INTERVAL MODEL LAYOUT VARIANT OPTIONS NUMBER … (no keyboard: 0 0, all empty) */
    char num[MAX_NEW + 2][16], *argv[MAX_NEW + 9];
    int n = 0;
    argv[n++] = "slynxsys";
    argv[n++] = "--new-device";
    snprintf(num[MAX_NEW], sizeof num[0], "%u", NEW_KEYS ? DELAY : 0);
    snprintf(num[MAX_NEW + 1], sizeof num[0], "%u", NEW_KEYS ? INTERVAL : 0);
    argv[n++] = num[MAX_NEW];
    argv[n++] = num[MAX_NEW + 1];
    for (int i = 1; i < 5; i++)
        argv[n++] = NEW_KEYS ? KEYS.part[i] : "";
    for (int i = 0; i < N_NEW; i++) {
        snprintf(num[i], sizeof num[0], "%s%d", NEW[i].keys ? "k" : "", NEW[i].id);
        argv[n++] = num[i];
    }
    argv[n] = NULL;
    sx_spawn(argv, NULL);
    N_NEW = NEW_KEYS = 0;
}
