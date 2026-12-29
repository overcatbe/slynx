/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-power: does what System → power says (~/.config/slynx/power, read again when it changes).
 *
 *   left alone        the screensaver, dim the screen, turn it off (DPMS), lock (slynxlock), sleep: from the last
 *                     key or mouse movement (X's idle time), each plugged in and on battery its
 *                     own; not while the window in front is fullscreen (a game, a film: its
 *                     _NET_WM_STATE, or slynx-wm's _SLYNX_DIRECT) or a program asks to keep the
 *                     screen on (a video playing: org.freedesktop.ScreenSaver.Inhibit, which we
 *                     answer on the session bus). X's own screen saver and DPMS times are ours
 *                     while we run (0: X blanks nothing by itself, 10 minutes as it comes, past
 *                     all of this); given back as they were when we end
 *   the disks         a notification when one gets full (slynxsys → System → Disks; diskfull.c)
 *   the charger       a notification when it's plugged in or out; a warning when the battery is
 *                     low, and sleep at the very end
 *   lid, power key    elogind leaves them to us (a "block" inhibitor), we do as set: the lid
 *                     from LidClosed, the power key as X's XF86PowerOff (ask: a window)
 *   at login          --login (the session's start, tools/slynx-session: once, not when we're started
 *                     again): the brightness set for it (login-light), and Bluetooth off when
 *                     ~/.config/slynx/bluetooth says off-at-login (slynxsys → Network → Bluetooth)
 *   before a sleep    a "delay" inhibitor: elogind waits for us to lock first
 *   the screensaver   what slynxsys → slynxsaver says (sx_saver_start) in a full-screen window of ours
 *                     that holds keyboard and mouse, so the first key or movement only ends it (and
 *                     goes nowhere else). The screen going off ends it; the lock coming starts
 *                     slynxlock --saver, which shows it on behind the lock until a key or the mouse;
 *                     locked already (Super+L): the lock is told (_SLYNX_LOCK_SAVER) and shows it.
 *                     slynxlock alone means locked by hand and may start with the screensaver at once
 *                     (saver-lock): what we lock ourselves says --saver or --no-saver
 *
 * Sleep, restart and shut down go through elogind (org.freedesktop.login1): no root needed for
 * the session in front of the screen. */
#define _GNU_SOURCE
#include "slynx.h"
#include "power.h"
#include "bt.h"
#include <X11/XF86keysym.h>
#include <X11/Xatom.h>
#include <X11/extensions/dpms.h>
#include <X11/extensions/scrnsaver.h>
#include <dbus/dbus.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOGIN "org.freedesktop.login1"
#define LOGIN_PATH "/org/freedesktop/login1"
#define TICK_MS 2000
#define MAX_INHIBIT 16

static SxApp *A;
static DBusConnection *SYS, *SES;
static PowerConf C;
static time_t CONF_MTIME;

/* what we did, so it can be undone */
static int DIMMED, DIM_FROM;            /* the brightness before dimming */
static int OFF, LOCKED_BY_IDLE, SLEPT_BY_IDLE, LOCK_SAVER;     /* LOCK_SAVER: it shows over the lock */
static Window SAVER_WIN;                /* the screensaver's window while it shows */
static pid_t SAVER_PID;
static int SAVER_X, SAVER_Y;            /* the pointer when it began: a little shake isn't a move */
static int WAS_PLUGGED = -1, WARNED, LOW_SLEPT;
static int BLOCK_FD = -1, DELAY_FD = -1;   /* elogind inhibitors (held open: closing one ends it) */
static int LID_CLOSED;
static struct timespec WOKE;            /* when it last woke from sleep */

/* programs asking to keep the screen on (org.freedesktop.ScreenSaver.Inhibit) */
static struct {
    dbus_uint32_t cookie;
    char owner[64];                     /* its name on the bus: gone, the ask goes too */
} INH[MAX_INHIBIT];
static int N_INH;
static dbus_uint32_t NEXT_COOKIE = 1;

/* started on its own (a grandchild: nothing left for us to wait for, no zombie when it ends) */

/* ---- telling: a notification (slynxnote shows it) ---- */
static void notify(const char *summary, const char *body, int urgent)
{
    SxNotify n = { .app = "slynx-power", .icon = "battery", .summary = summary, .body = body,
                   .timeout_ms = urgent ? 0 : 6000, .urgent = urgent };     /* urgent: stays until clicked */
    sx_notify_full(&n);
}

/* ---- elogind ---- (1: it said yes) */
static int login_call(const char *method, int interactive)
{
    if (!SYS)
        return 0;
    DBusMessage *m = dbus_message_new_method_call(LOGIN, LOGIN_PATH, LOGIN ".Manager", method);
    dbus_bool_t ask = interactive ? TRUE : FALSE;
    dbus_message_append_args(m, DBUS_TYPE_BOOLEAN, &ask, DBUS_TYPE_INVALID);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 5000, &e);
    dbus_message_unref(m);
    if (r) {
        dbus_message_unref(r);
        return 1;
    }
    fprintf(stderr, "slynx-power: %s: %s\n", method, e.message);
    dbus_error_free(&e);
    return 0;
}

/* an inhibitor: "what" (handle-lid-switch:handle-power-key, or sleep), mode block or delay */
static int INHIBIT_QUIET;               /* asking again (delay_again): no word for every no */

static int inhibit(const char *what, const char *why, const char *mode)
{
    if (!SYS)
        return -1;
    DBusMessage *m = dbus_message_new_method_call(LOGIN, LOGIN_PATH, LOGIN ".Manager", "Inhibit");
    const char *who = "slynx-power";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &what, DBUS_TYPE_STRING, &who, DBUS_TYPE_STRING, &why,
                             DBUS_TYPE_STRING, &mode, DBUS_TYPE_INVALID);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 3000, &e);
    dbus_message_unref(m);
    int fd = -1;
    if (r) {
        dbus_message_get_args(r, NULL, DBUS_TYPE_UNIX_FD, &fd, DBUS_TYPE_INVALID);
        dbus_message_unref(r);
    } else {
        if (!INHIBIT_QUIET)
            fprintf(stderr, "slynx-power: elogind won't let us %s: %s\n", what, e.message);
        dbus_error_free(&e);
    }
    return fd;
}

/* "wait for me before sleeping" (the screen locked first): asked for at the start and again on
 * waking; right after waking elogind is still finishing the sleep and says no ("already running"),
 * so: again every second until it says yes. Without it the next sleep wouldn't wait for the lock */
static void delay_again(SxApp *app, void *data)
{
    (void) data;
    static int tries;
    if (DELAY_FD >= 0 || !SYS)
        return;
    INHIBIT_QUIET = tries > 0;
    DELAY_FD = inhibit("sleep", "lock the screen first", "delay");
    INHIBIT_QUIET = 0;
    if (DELAY_FD >= 0) {
        if (tries)
            fprintf(stderr, "slynx-power: the next sleep waits for the lock again (asked %d times)\n", tries + 1);
        tries = 0;
        return;
    }
    tries++;
    sx_after(app, tries < 60 ? 1000 : 10000, delay_again, NULL);
}

static int lid_closed(void)
{
    DBusMessage *m = dbus_message_new_method_call(LOGIN, LOGIN_PATH, "org.freedesktop.DBus.Properties", "Get");
    const char *iface = LOGIN ".Manager", *prop = "LidClosed";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 2000, NULL);
    dbus_message_unref(m);
    dbus_bool_t b = FALSE;
    if (r) {
        DBusMessageIter it, v;
        if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&it, &v);
            if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_BOOLEAN)
                dbus_message_iter_get_basic(&v, &b);
        }
        dbus_message_unref(r);
    }
    return b;
}

/* ---- locking ---- */
static int lock_is_up(void);

/* ours: the lock of this screen, up or just starting. Another person's on their own screen is none of it */
static int locker_running(void)
{
    if (lock_is_up())
        return 1;
    DIR *d = opendir("/proc");
    char want[128];
    snprintf(want, sizeof want, "%s", DisplayString(A->dpy));
    char *colon = strrchr(want, ':');
    if (colon && strchr(colon, '.'))        /* ":0.0" is ":0" */
        *strchr(colon, '.') = 0;
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        char p[300], comm[32] = "";
        struct stat st;
        snprintf(p, sizeof p, "/proc/%s", e->d_name);
        if (e->d_name[0] < '1' || e->d_name[0] > '9' || stat(p, &st) != 0 || st.st_uid != getuid())
            continue;
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "re");
        if (f && !fgets(comm, sizeof comm, f))
            *comm = 0;
        if (f)
            fclose(f);
        if (strcmp(comm, "slynxlock\n"))
            continue;
        snprintf(p, sizeof p, "/proc/%s/environ", e->d_name);
        if (!(f = fopen(p, "re")))
            continue;
        char *v = NULL;
        size_t cap = 0, dl = strlen(want);
        while (!found && getdelim(&v, &cap, 0, f) > 0)
            found = !strncmp(v, "DISPLAY=", 8) && !strncmp(v + 8, want, dl) && (!v[8 + dl] || v[8 + dl] == '.');
        free(v);
        fclose(f);
    }
    if (d)
        closedir(d);
    return found;
}

static int LOCK_OWED;                   /* it should be locked and isn't yet: lock_watch tries every second */

static void lock_now(void)
{
    LOCK_OWED = 1;
    if (!locker_running())
        sx_spawn_sh("slynxlock", NULL);
}

/* ---- the screensaver ---- */
static void saver_stop(void)
{
    if (!SAVER_WIN)
        return;
    XUngrabKeyboard(A->dpy, CurrentTime);
    XUngrabPointer(A->dpy, CurrentTime);
    sx_saver_stop(SAVER_PID);
    XDestroyWindow(A->dpy, SAVER_WIN);
    XFlush(A->dpy);
    SAVER_WIN = 0;
    SAVER_PID = 0;
}

/* full screen, the pointer hidden, keyboard and mouse ours: a key or a movement ends it at once and
 * reaches nothing under it. Another program holding them (a menu open): not now, the next tick */
static void saver_start(void)
{
    Display *d = A->dpy;
    int sw = DisplayWidth(d, A->screen), sh = DisplayHeight(d, A->screen);
    XSetWindowAttributes at = { .override_redirect = True, .background_pixel = BlackPixel(d, A->screen),
                                .event_mask = KeyPressMask | ButtonPressMask | PointerMotionMask };
    Window w = XCreateWindow(d, A->root, 0, 0, (unsigned) sw, (unsigned) sh, 0, CopyFromParent, InputOutput,
                             CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &at);
    static char none[8];
    XColor black = { 0 };
    Pixmap blank = XCreateBitmapFromData(d, w, none, 8, 8);
    Cursor hidden = XCreatePixmapCursor(d, blank, blank, &black, &black, 0, 0);
    XFreePixmap(d, blank);
    XDefineCursor(d, w, hidden);
    XMapRaised(d, w);
    XSync(d, False);
    if (XGrabKeyboard(d, w, False, GrabModeAsync, GrabModeAsync, CurrentTime) != GrabSuccess ||
        XGrabPointer(d, w, False, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, hidden,
                     CurrentTime) != GrabSuccess) {
        XUngrabKeyboard(d, CurrentTime);
        XDestroyWindow(d, w);
        XFreeCursor(d, hidden);
        return;
    }
    XFreeCursor(d, hidden);
    Window r, c;
    int wx, wy;
    unsigned mask;
    XQueryPointer(d, A->root, &r, &c, &SAVER_X, &SAVER_Y, &wx, &wy, &mask);
    SAVER_WIN = w;
    SAVER_PID = sx_saver_start(A, w);
}

/* slynxlock holds keyboard and mouse: it says so with _SLYNX_LOCKED (its pid) on the root window,
 * removed when the right password opens it. 0: not set */
static long lock_pid(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long pid = 0;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False), 0, 1, False, XA_CARDINAL,
                           &type, &format, &n, &after, &data) == Success && data && n == 1 && format == 32)
        pid = *(long *) data;
    if (data)
        XFree(data);
    return pid;
}

static int lock_is_up(void)
{
    long pid = lock_pid();
    char p[64], comm[32] = "";
    if (pid <= 0)
        return 0;
    snprintf(p, sizeof p, "/proc/%ld/comm", pid);       /* by name too: a dead one's number may be another program's */
    FILE *f = fopen(p, "re");
    if (f && !fgets(comm, sizeof comm, f))
        *comm = 0;
    if (f)
        fclose(f);
    return !strcmp(comm, "slynxlock\n");
}

/* the watchdog, every second: locked, but slynxlock is gone without the password (killed, crashed,
 * its X connection cut): the property is still there with a dead pid, so it locks again at once */
static void lock_watch(SxApp *app, void *data)
{
    (void) data;
    long pid = lock_pid();
    if (lock_is_up())
        LOCK_OWED = 0;
    else if (pid > 0 && !locker_running()) {
        fprintf(stderr, "slynx-power: slynxlock (pid %ld) ended without the password: locked again\n", pid);
        sx_spawn_sh("slynxlock --no-saver", NULL);
    } else if (LOCK_OWED && !sx_in_path("slynxlock")) {
        LOCK_OWED = 0;                      /* nothing to lock with */
    } else if (LOCK_OWED && !locker_running()) {
        sx_spawn_sh("slynxlock --no-saver 2>/dev/null", NULL);     /* a program held the keyboard then: till it's locked, after a sleep too */
    }
    sx_after(app, LOCK_OWED ? 250 : 1000, lock_watch, NULL);    /* (soon: opened again at once by a finger, it stays open) */
}

/* before the lid's dark screen and before sleeping: locked for real, not a fixed guess. slynxlock
 * that couldn't take the keyboard (another program held it) ends: started again, three times at
 * most; at most ms long, then it goes on either way (elogind waits only so long), and lock_watch goes on trying */
static void lock_and_wait(int ms)
{
    LOCK_OWED = 1;
    int tries = 0, started = -1000;
    for (int t = 0; t < ms; t += 50) {
        if (lock_is_up()) {
            LOCK_OWED = 0;
            return;
        }
        if (!locker_running() && t - started >= 400 && tries < 3) {
            sx_spawn_sh("slynxlock --no-saver", NULL);
            started = t;
            tries++;
        }
        usleep(50000);
    }
    fprintf(stderr, "slynx-power: the screen didn't lock in time\n");
}

/* the screen off now (DPMS); any key or movement turns it on again */
static void screen_off(void)
{
    int ev, err;
    if (DPMSQueryExtension(A->dpy, &ev, &err)) {
        DPMSEnable(A->dpy);
        DPMSForceLevel(A->dpy, DPMSModeOff);
        XFlush(A->dpy);
    }
    OFF = 1;
}

static void go_to_sleep(void)
{
    /* the lock comes from PrepareForSleep (elogind waits for us), so the screen is locked when
     * it wakes up again */
    login_call("Suspend", 0);
}

/* X's own screen saver and DPMS times: 0 while we run (we dim and turn off ourselves, and keep it
 * on for a film); X's as they were, back at the end */
static struct { int saved, timeout, interval, blank, expose; CARD16 standby, suspend, off; } XS;

static void x_timers_take(void)
{
    Display *d = A->dpy;
    int ev, err;
    XGetScreenSaver(d, &XS.timeout, &XS.interval, &XS.blank, &XS.expose);
    XSetScreenSaver(d, 0, XS.interval, XS.blank, XS.expose);
    if (DPMSQueryExtension(d, &ev, &err)) {
        DPMSGetTimeouts(d, &XS.standby, &XS.suspend, &XS.off);
        DPMSSetTimeouts(d, 0, 0, 0);
    }
    XS.saved = 1;
    XFlush(d);
}

static void x_timers_give_back(void)
{
    Display *d = A->dpy;
    int ev, err;
    if (!XS.saved)
        return;
    XSetScreenSaver(d, XS.timeout, XS.interval, XS.blank, XS.expose);
    if (DPMSQueryExtension(d, &ev, &err))
        DPMSSetTimeouts(d, XS.standby, XS.suspend, XS.off);
    XS.saved = 0;
    XFlush(d);
}

static int screen_kept_on(void)
{
    if (N_INH > 0)
        return 1;
    if (sx_front_fullscreen(A))
        return 1;
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long direct = 0;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_DIRECT", False), 0, 1, False, XA_CARDINAL,
                           &type, &format, &n, &after, &data) == Success && data && n == 1)
        direct = *(long *) data;
    if (data)
        XFree(data);
    return direct == 1;
}

/* the brightness before dimming, written down: if we die while dimmed (killed, a crash, the power
 * button held), the next start puts it back, instead of leaving the screen dark for good */
static const char *dim_file(void)
{
    static char p[1024];
    const char *x = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(p, sizeof p, "%s/slynx/dimmed-from", x);
    else
        snprintf(p, sizeof p, "%s/.local/state/slynx/dimmed-from", h ? h : ".");
    return p;
}

static void undim(void)
{
    if (DIMMED) {
        backlight_set(DIM_FROM);
        DIMMED = 0;
    }
    unlink(dim_file());
}

/* started after a death while dimmed: the brightness from before */
static void undim_left_over(void)
{
    FILE *f = fopen(dim_file(), "r");
    if (!f)
        return;
    int v = 0;
    if (fscanf(f, "%d", &v) == 1 && v > 0) {
        backlight_set(v);
        fprintf(stderr, "slynx-power: the screen was left dimmed; brightness %d again\n", v);
    }
    fclose(f);
    unlink(dim_file());
}

/* ---- at login, once ---- */
/* Bluetooth off: BlueZ switches an adapter on by itself when it finds it, maybe a moment after us, so it's
 * looked at each second, 30 at most, until it was on (and goes off) or has stayed off */
static int BT_LOOKS, BT_STAYED_OFF;

static void bt_look(SxApp *a, void *d);

static void bt_off_done(int ok, const char *why)
{
    if (ok)
        return;
    fprintf(stderr, "slynx-power: Bluetooth not off: %s\n", why);
    if (++BT_LOOKS < 30)
        sx_after(A, 1000, bt_look, NULL);
}

static void bt_seen(const BtAdapter *a, const BtDev *dev, int n)
{
    (void) dev, (void) n;
    if (a->present && a->powered)
        bt_power(0, bt_off_done);
    else if (!(a->present && ++BT_STAYED_OFF >= 3) && ++BT_LOOKS < 30)
        sx_after(A, 1000, bt_look, NULL);
}

static void bt_look(SxApp *a, void *d)
{
    (void) a, (void) d;
    bt_read_async(bt_seen);
}

static void at_login(void)
{
    int now, max;
    if (C.login_light && backlight_get(&now, &max)) {
        int to = (int) ((long) max * C.login_light / 100);
        backlight_set(to > 0 ? to : 1);
    }
    if (sx_setting_bool("bluetooth", "off-at-login", 0) && bt_init(A, NULL, 0))
        bt_look(A, NULL);
}

/* the screensaver over the lock, on or off: slynxlock does it (on_other). A message, not a signal: a slynxlock that
 * doesn't know it goes on as it is */
static void lock_saver(int on)
{
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = A->root;
    e.xclient.message_type = XInternAtom(A->dpy, "_SLYNX_LOCK_SAVER", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = on;
    XSendEvent(A->dpy, A->root, False, StructureNotifyMask, &e);
    XFlush(A->dpy);
    LOCK_SAVER = on;
}

/* SIGTERM, SIGINT, SIGHUP: brightness back first, then gone */
static volatile sig_atomic_t QUIT;
static void on_quit(int sig)
{
    (void) sig;
    QUIT = 1;
}

static void idle_tick(int where)
{
    XScreenSaverInfo *info = XScreenSaverAllocInfo();
    if (!info)
        return;
    XScreenSaverQueryInfo(A->dpy, A->root, info);
    long idle_s = (long) (info->idle / 1000);
    XFree(info);
    if (idle_s < TICK_MS / 1000 + 1) {  /* someone's there: everything back */
        saver_stop();
        undim();
        OFF = LOCKED_BY_IDLE = SLEPT_BY_IDLE = LOCK_SAVER = 0;
        return;
    }
    if (screen_kept_on())
        return;
    int dim = C.dim[where] * 60, off = C.off[where] * 60, lock = C.lock[where] * 60, sleep = C.sleep[where] * 60;
    int saver = C.saver[where] * 60;
    if (saver && idle_s >= saver && !SAVER_WIN && !OFF && !LOCKED_BY_IDLE && !locker_running())
        saver_start();
    else if (saver && idle_s >= saver && !SAVER_WIN && !OFF && !LOCK_SAVER && lock_is_up())
        lock_saver(1);                  /* locked by hand, or before the screensaver was due */
    if (dim && idle_s >= dim && !DIMMED && !OFF) {
        int now, max;
        if (backlight_get(&now, &max) && now > 0) {
            DIM_FROM = now;
            FILE *df = fopen(dim_file(), "w");
            if (df) {
                fprintf(df, "%d\n", now);
                fclose(df);
            }
            int to = now * C.dim_to / 100;
            backlight_set(to > 0 ? to : 1);
            DIMMED = 1;
        }
    }
    if (off && idle_s >= off && !OFF) {
        saver_stop();                   /* dark anyway: the graphics card may rest */
        if (saver)
            lock_saver(0);
        screen_off();
    }
    static int lock_tries;
    if (!(lock && idle_s >= lock))
        lock_tries = 0;
    else if (!LOCKED_BY_IDLE && lock_is_up())
        LOCKED_BY_IDLE = 1;             /* only now: a menu or a game holding the keyboard makes slynxlock give up */
    else if (!LOCKED_BY_IDLE && !locker_running()) {
        /* the screensaver showing (or due by now): slynxlock shows it on behind the lock */
        int with_saver = SAVER_WIN || (saver && !OFF);
        saver_stop();
        char cmd[80];                   /* again every tick till it's up; its words only the first time */
        snprintf(cmd, sizeof cmd, "slynxlock%s%s", with_saver ? " --saver" : " --no-saver", lock_tries++ ? " 2>/dev/null" : "");
        sx_spawn_sh(cmd, NULL);
    }
    if (sleep && idle_s >= sleep && !SLEPT_BY_IDLE) {
        SLEPT_BY_IDLE = 1;
        saver_stop();
        go_to_sleep();
    }
}

/* ---- the disks (diskfull.c): a minute after the login, then every ten ---- */
static void disk_full(const char *summary, const char *body)
{
    SxNotify n = { .app = "slynx-power", .icon = "drive-harddisk", .summary = summary, .body = body,
                   .timeout_ms = 0, .urgent = 1 };          /* stays until clicked */
    sx_notify_full(&n);
}

static void disks_tick(SxApp *app, void *data)
{
    (void) data;
    disk_full_check(disk_full);
    sx_after(app, 10 * 60 * 1000, disks_tick, NULL);
}

/* ---- the battery ---- */
/* whose times count; while that isn't known yet, the ones from before */
static int where_now(int has, const Battery *b)
{
    static int where = PW_AC;
    if (!has)
        where = PW_AC;
    else if (!b->unsure)
        where = b->plugged ? PW_AC : PW_BAT;
    return where;
}

static void battery_tick(Battery *b)
{
    if (!b->present || b->unsure)
        return;
    if (WAS_PLUGGED >= 0 && b->plugged != WAS_PLUGGED) {
        char body[160] = "";
        if (b->plugged)
            snprintf(body, sizeof body, _("%d %%, charging"), b->percent);
        else if (b->minutes >= 0)
            snprintf(body, sizeof body, _("%d %%, about %d h %02d min left"), b->percent, b->minutes / 60,
                     b->minutes % 60);
        else
            snprintf(body, sizeof body, "%d %%", b->percent);
        notify(b->plugged ? _("Plugged in") : _("On battery"), body, 0);
        WARNED = LOW_SLEPT = 0;
    }
    WAS_PLUGGED = b->plugged;
    if (b->plugged || b->charging)
        return;
    if (C.low_warn && b->percent <= C.low_warn && !WARNED) {
        char body[160];
        snprintf(body, sizeof body, C.low_sleep ? _("%d %% left. Plug the charger in soon; it goes to sleep by itself at the very end.")
                                                : _("%d %% left. Plug the charger in soon."), b->percent);
        notify(_("Battery low"), body, 1);
        WARNED = 1;
    }
    if (C.low_sleep && b->percent <= C.low_sleep && !LOW_SLEPT) {
        LOW_SLEPT = 1;
        notify(_("Battery empty"), _("Going to sleep now, so nothing is lost."), 1);
        go_to_sleep();
    }
}

/* the charge limit as set (the kernel forgets it at every start, some firmware on waking too):
 * through pkexec and slynx-roothelper, which polkit lets the person at the computer run without a
 * password. Checked at every tick, as the battery may show up only after login; a try at most once a
 * minute, and after LIMIT_TRIES that changed nothing it rests (one line on stderr) until it wakes from
 * sleep or the settings change. */
#define LIMIT_TRIES 5
#define LIMIT_EVERY 60
static int LIMIT_TRIED;
static time_t LIMIT_NEXT;

static void charge_limit_again(void)
{
    LIMIT_TRIED = 0;
    LIMIT_NEXT = 0;
}

static void charge_limit(const Battery *b)
{
    if (!C.charge_limit || !b->limit)   /* not wanted, or this battery has no limit (yet) */
        return;
    if (b->limit == C.charge_limit) {
        charge_limit_again();
        return;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec < LIMIT_NEXT || LIMIT_TRIED > LIMIT_TRIES)
        return;
    if (LIMIT_TRIED++ == LIMIT_TRIES) {  /* the last try had its minute too: rest, and say so once */
        fprintf(stderr, "slynx-power: the battery charges to %d %%, not %d %%: %d tries with pkexec "
                "slynx-roothelper changed nothing; again after sleep or a change in the settings\n",
                b->limit, C.charge_limit, LIMIT_TRIES);
        return;
    }
    LIMIT_NEXT = now.tv_sec + LIMIT_EVERY;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "pkexec %s/slynx-roothelper charge-limit %d", LIBEXECDIR, C.charge_limit);
    sx_spawn_sh(cmd, NULL);
}

static void conf_tick(void)
{
    struct stat st;
    time_t m = stat(power_conf_path(), &st) == 0 ? st.st_mtime : 0;
    if (m != CONF_MTIME) {
        CONF_MTIME = m;
        power_conf_load(&C);
        charge_limit_again();
    }
}

static void tick(SxApp *app, void *data)
{
    (void) data;
    if (QUIT) {
        saver_stop();                   /* nothing of ours left on the screen */
        undim();
        x_timers_give_back();
        app->quit = 1;
        return;
    }
    conf_tick();
    Battery b;
    int has = battery_read(&b);
    if (has) {
        battery_tick(&b);
        charge_limit(&b);
    }
    idle_tick(where_now(has, &b));
    sx_after(A, TICK_MS, tick, NULL);
}

/* ---- the lid ----
 * Shutting down waits LID_OFF_MS: opened again by then, nothing happens. No password question from
 * elogind (nobody sees it now): if it says no, the screen is locked and off instead */
#define LID_OFF_MS 10000
static int LID_TIMER;

static void lid_lock(void)              /* as XFCE does: locked, the screen dark, the computer awake */
{
    lock_and_wait(2000);                /* the lock up first */
    screen_off();
}

static void lid_off(SxApp *app, void *data)
{
    (void) app; (void) data;
    LID_TIMER = 0;
    if (lid_closed() && !login_call("PowerOff", 0))     /* asked again: only a lid closed now counts */
        lid_lock();
}

static void lid_changed(int closed)
{
    if (closed == LID_CLOSED)
        return;
    LID_CLOSED = closed;
    if (LID_TIMER) {
        sx_after_cancel(A, LID_TIMER);
        LID_TIMER = 0;
    }
    if (!closed)
        return;
    Battery b;
    int has = battery_read(&b);
    int where = where_now(has, &b);
    switch (C.lid[where]) {
    case LID_SLEEP: go_to_sleep(); break;
    case LID_LOCK: lid_lock(); break;
    case LID_OFF: LID_TIMER = sx_after(A, LID_OFF_MS, lid_off, NULL); break;
    default: break;
    }
}

/* ---- the power key: ask (sx_ask_full: Shut down red, the keyboard on Cancel), sleep or shut down ---- */
static SxWindow *ASK;

static void on_choice(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    ASK = NULL;
    if (button == 1)
        go_to_sleep();
    else if (button == 2)
        login_call("Reboot", 1);
    else if (button == 3)
        login_call("PowerOff", 1);
}

static void power_key(void)
{
    /* some laptops (AMD, ASUS) send a power key press as they wake up: not you pressing it */
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (WOKE.tv_sec && now.tv_sec - WOKE.tv_sec < 4)
        return;
    if (C.button == BTN_SLEEP) {
        go_to_sleep();
        return;
    }
    if (C.button == BTN_OFF) {
        login_call("PowerOff", 1);
        return;
    }
    if (ASK) {
        XRaiseWindow(A->dpy, ASK->win);
        return;
    }
    const char *const B[] = { _("Cancel"), _("Sleep"), _("Restart"), _("Shut down") };
    SxAskOpts o = { .danger = 1 };
    ASK = sx_ask_full(A, NULL, _("Power"), _("What now?"), B, 4, &o, on_choice, NULL);
}

/* the screen brightness keys: 5 % a press (never quite dark), through elogind; slynx-wm shows it
 * (_SLYNX_OSD on the root window, its media.c) */
static void brightness_key(int up)
{
    int now, max;
    if (!backlight_get(&now, &max))
        return;
    int step = max / 20 > 0 ? max / 20 : 1, to = now + (up ? step : -step);
    to = to > max ? max : to < 1 ? 1 : to;
    if (to != now && !backlight_set(to))
        return;
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = A->root;
    e.xclient.message_type = XInternAtom(A->dpy, "_SLYNX_OSD", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = 'b';
    e.xclient.data.l[1] = (long) ((to * 100L + max / 2) / max);
    XSendEvent(A->dpy, A->root, False, SubstructureRedirectMask, &e);
    XFlush(A->dpy);
}

static void on_x(SxApp *app, XEvent *ev, void *data)
{
    (void) app; (void) data;
    if (SAVER_WIN && (ev->type == KeyPress || ev->type == ButtonPress)) {
        saver_stop();                   /* the screensaver's: it only ends it */
        return;
    }
    if (SAVER_WIN && ev->type == MotionNotify) {
        if (abs(ev->xmotion.x_root - SAVER_X) > 4 || abs(ev->xmotion.y_root - SAVER_Y) > 4)
            saver_stop();
        return;
    }
    if (ev->type != KeyPress)
        return;
    KeySym ks = XLookupKeysym(&ev->xkey, 0);
    if (ks == XF86XK_PowerOff)
        power_key();
    else if (ks == XF86XK_MonBrightnessUp || ks == XF86XK_MonBrightnessDown)
        brightness_key(ks == XF86XK_MonBrightnessUp);
}

/* ---- the system bus: elogind's signals ---- */
static DBusHandlerResult sys_filter(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_is_signal(m, LOGIN ".Manager", "PrepareForSleep")) {
        dbus_bool_t going = FALSE;
        dbus_message_get_args(m, NULL, DBUS_TYPE_BOOLEAN, &going, DBUS_TYPE_INVALID);
        if (going) {
            if (C.lock_sleep)
                lock_and_wait(4000);    /* locked for real before it goes dark. Longer than slynxlock waits (2.5 s) when another
                                         * program says it is the lock; elogind gives 5 */
            if (DELAY_FD >= 0) {
                close(DELAY_FD);        /* we're ready: elogind may go on */
                DELAY_FD = -1;
            }
        } else {
            clock_gettime(CLOCK_MONOTONIC, &WOKE);
            charge_limit_again();
            undim();
            OFF = 0;
            delay_again(A, NULL);       /* elogind may still say no now: asked again until yes */
        }
    } else if (dbus_message_is_signal(m, "org.freedesktop.DBus.Properties", "PropertiesChanged")) {
        lid_changed(lid_closed());
    } else if (dbus_message_is_signal(m, LOGIN ".Session", "Lock")) {
        lock_now();                     /* loginctl lock-session */
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* ---- the session bus: org.freedesktop.ScreenSaver, for programs that want the screen on ---- */
static void drop_owner(const char *owner)
{
    for (int i = 0; i < N_INH;)
        if (!strcmp(INH[i].owner, owner))
            INH[i] = INH[--N_INH];
        else
            i++;
}

static DBusHandlerResult ses_handle(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) data;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
        /* from the bus itself only: a fake "the player quit" would drop its keep-awake */
        if (!(dbus_message_get_sender(m) && !strcmp(dbus_message_get_sender(m), "org.freedesktop.DBus")))
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        const char *name, *old, *new;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &new,
                                  DBUS_TYPE_INVALID) && name[0] == ':' && !*new)
            drop_owner(name);           /* a program gone: its ask goes with it */
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL ||
        strcmp(dbus_message_get_interface(m) ? dbus_message_get_interface(m) : "", "org.freedesktop.ScreenSaver"))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *member = dbus_message_get_member(m);
    DBusMessage *r = NULL;
    if (!strcmp(member, "Inhibit")) {
        if (N_INH < MAX_INHIBIT) {
            INH[N_INH].cookie = NEXT_COOKIE++;
            snprintf(INH[N_INH].owner, sizeof INH[0].owner, "%s", dbus_message_get_sender(m));
            r = dbus_message_new_method_return(m);
            dbus_message_append_args(r, DBUS_TYPE_UINT32, &INH[N_INH].cookie, DBUS_TYPE_INVALID);
            N_INH++;
        } else {
            r = dbus_message_new_error(m, DBUS_ERROR_LIMITS_EXCEEDED, "too many");
        }
    } else if (!strcmp(member, "UnInhibit")) {
        dbus_uint32_t cookie = 0;
        dbus_message_get_args(m, NULL, DBUS_TYPE_UINT32, &cookie, DBUS_TYPE_INVALID);
        for (int i = 0; i < N_INH; i++)
            if (INH[i].cookie == cookie) {
                INH[i] = INH[--N_INH];
                break;
            }
        r = dbus_message_new_method_return(m);
    } else if (!strcmp(member, "SimulateUserActivity")) {
        XResetScreenSaver(A->dpy);
        XFlush(A->dpy);
        r = dbus_message_new_method_return(m);
    } else if (!strcmp(member, "GetActive")) {
        dbus_bool_t on = locker_running();
        r = dbus_message_new_method_return(m);
        dbus_message_append_args(r, DBUS_TYPE_BOOLEAN, &on, DBUS_TYPE_INVALID);
    } else if (!strcmp(member, "Lock")) {
        lock_now();
        r = dbus_message_new_method_return(m);
    } else {
        r = dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, member);
    }
    dbus_connection_send(c, r, NULL);
    dbus_message_unref(r);
    return DBUS_HANDLER_RESULT_HANDLED;
}

static void start_buses(void)
{
    SYS = dbus_bus_get_private(DBUS_BUS_SYSTEM, NULL);
    if (SYS) {
        dbus_connection_set_exit_on_disconnect(SYS, FALSE);
        dbus_bus_add_match(SYS, "type='signal',interface='" LOGIN ".Manager',member='PrepareForSleep'", NULL);
        dbus_bus_add_match(SYS, "type='signal',interface='org.freedesktop.DBus.Properties',"
                                "path='" LOGIN_PATH "',arg0='" LOGIN ".Manager'", NULL);
        dbus_bus_add_match(SYS, "type='signal',interface='" LOGIN ".Session',member='Lock'", NULL);
        dbus_connection_add_filter(SYS, sys_filter, NULL, NULL);
        BLOCK_FD = inhibit("handle-lid-switch:handle-power-key", "slynx decides (System → power)", "block");
        delay_again(A, NULL);
        LID_CLOSED = lid_closed();
        sx_dbus_watch(A, SYS, NULL);
    }
    SES = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (SES) {
        dbus_connection_set_exit_on_disconnect(SES, FALSE);
        int r = dbus_bus_request_name(SES, "org.freedesktop.ScreenSaver", DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL);
        if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
            fprintf(stderr, "slynx-power: someone else answers org.freedesktop.ScreenSaver\n");
        static const DBusObjectPathVTable vt = { .message_function = ses_handle };
        dbus_connection_register_object_path(SES, "/ScreenSaver", &vt, NULL);
        dbus_connection_register_object_path(SES, "/org/freedesktop/ScreenSaver", &vt, NULL);
        dbus_bus_add_match(SES, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                                "member='NameOwnerChanged'", NULL);
        dbus_connection_add_filter(SES, ses_handle, NULL, NULL);
        sx_dbus_watch(A, SES, NULL);
    }
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynx-power"))
        return 0;
    struct sigaction sq = { .sa_handler = on_quit };   /* no SA_RESTART: the wait wakes up */
    sigaction(SIGTERM, &sq, NULL);
    sigaction(SIGINT, &sq, NULL);
    sigaction(SIGHUP, &sq, NULL);
    {
        char d[1024];
        snprintf(d, sizeof d, "%s", dim_file());
        char *slash = strrchr(d, '/');
        if (slash) {
            *slash = 0;
            mkdir(d, 0755);
        }
    }
    A = sx_open();
    if (!A) {
        fprintf(stderr, "slynx-power: no X display\n");
        return 1;
    }
    A->stay = 1;
    int ev, err;
    if (!XScreenSaverQueryExtension(A->dpy, &ev, &err))
        fprintf(stderr, "slynx-power: X has no MIT-SCREEN-SAVER: no idle times\n");
    /* the power key: ours (elogind leaves it to us) */
    /* and the screen brightness keys */
    static const KeySym OURS[] = { XF86XK_PowerOff, XF86XK_MonBrightnessUp, XF86XK_MonBrightnessDown };
    for (int i = 0; i < 3; i++) {
        KeyCode kc = XKeysymToKeycode(A->dpy, OURS[i]);
        if (kc)
            XGrabKey(A->dpy, kc, AnyModifier, A->root, True, GrabModeAsync, GrabModeAsync);
    }
    A->on_other = on_x;
    power_conf_load(&C);
    struct stat st;
    CONF_MTIME = stat(power_conf_path(), &st) == 0 ? st.st_mtime : 0;
    undim_left_over();
    if (argc > 1 && !strcmp(argv[1], "--login"))
        at_login();
    x_timers_take();
    start_buses();
    tick(A, NULL);
    sx_after(A, 1000, lock_watch, NULL);
    sx_after(A, 60 * 1000, disks_tick, NULL);
    sx_main(A);
    x_timers_give_back();
    return 0;
}
