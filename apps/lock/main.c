/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxlock: the screen locked. The desktop's gradient over everything, a password field in the
 * middle, nothing else. The keyboard and the mouse belong to it until your password opens it.
 *
 *   the picture   the desktop slynx-wm painted (the root window's _XROOTPMAP_ID), else the
 *                 theme's background colour
 *   the password  checked by PAM as you (pam_unix asks its own helper, unix_chkpwd, for your
 *                 password): the service "slynxlock" if /etc/pam.d has it, else "xscreensaver"
 *                 or "xlock", which Slackware has for its screen lockers
 *   the grab      keyboard and pointer; when another program holds them (a menu open), tried
 *                 again until it lets go
 *
 *   the logo      slynx's lynx, big, and its name over the panel (the icon theme's "slynx")
 *   the words     in lolcat : a wrong password, and Caps Lock on, which it checks four
 *                 times a second
 *
 * Started by slynx-power (idle, lid, before sleeping), slynxnav's "Lock screen", or by hand. */
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <limits.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static SxApp *A;
static SxWindow *W;
static SxWidget *FIELD, *SAY, *CAPS;
static SxImage *LYNX;                   /* slynx's logo over the panel: the lynx and the name */
#define LYNX_PX 96
static Picture DESK;                    /* the desktop's picture, or None */
static int GRABBED;
static char USER[64];
static const char *PASSWORD;            /* only while PAM asks */

static int pam_talk(int n, const struct pam_message **msg, struct pam_response **resp, void *data)
{
    (void) data;
    struct pam_response *r = calloc((size_t) n, sizeof *r);
    if (!r)
        return PAM_BUF_ERR;
    for (int i = 0; i < n; i++)
        if (msg[i]->msg_style == PAM_PROMPT_ECHO_OFF || msg[i]->msg_style == PAM_PROMPT_ECHO_ON)
            r[i].resp = strdup(PASSWORD ? PASSWORD : "");
    *resp = r;
    return PAM_SUCCESS;
}

static const char *service(void)
{
    static const char *const S[] = { "slynxlock", "xscreensaver", "xlock" };
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) {
        char p[64];
        snprintf(p, sizeof p, "/etc/pam.d/%s", S[i]);
        if (access(p, R_OK) == 0)
            return S[i];
    }
    return "login";
}

static int check(const char *password)
{
    struct pam_conv conv = { pam_talk, NULL };
    pam_handle_t *h = NULL;
    if (pam_start(service(), USER, &conv, &h) != PAM_SUCCESS)
        return 0;
    PASSWORD = password;
    int r = pam_authenticate(h, 0);
    PASSWORD = NULL;
    if (r == PAM_SUCCESS)
        pam_setcred(h, PAM_REFRESH_CRED);
    pam_end(h, r);
    return r == PAM_SUCCESS;
}

static void on_enter(SxWidget *w, void *data)
{
    (void) data;
    char pw[512];
    snprintf(pw, sizeof pw, "%s", sx_entry_get(w));
    sx_entry_set(w, "");
    if (!*pw)
        return;
    sx_label_set(SAY, _("CHEKKIN…"));
    sx_window_flush(W);
    XFlush(A->dpy);
    int ok = check(pw);
    explicit_bzero(pw, sizeof pw);
    if (ok) {
        XDeleteProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False));
        XUngrabKeyboard(A->dpy, CurrentTime);
        XUngrabPointer(A->dpy, CurrentTime);
        A->quit = 1;
        return;
    }
    sx_label_set(SAY, _("OH NOES, WRONG PASSWERD"));
}

static int panel_height(void)
{
    return sx_control_height(A) + 2 * (sx_font_height(A->font_small) + 2) + sx_px(A, 66);
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    if (DESK)
        XRenderComposite(A->dpy, PictOpSrc, DESK, None, c->pic, 0, 0, 0, 0, 0, 0, (unsigned) w->w, (unsigned) w->h);
    else
        sx_fill(c, &A->theme.bg, 0, 0, w->w, w->h);
    /* a panel in the middle, under the field */
    SxTheme *t = &A->theme;
    int pw = sx_px(A, 360), ph = panel_height();
    int px = (w->w - pw) / 2, py = (w->h - ph) / 2;
    sx_rrect_border(c, &t->surface, &t->border, px, py, pw, ph, sx_px(A, t->radius), 1);
    /* slynx's logo over the panel: the lynx, big, its name under it (in the theme's colours) */
    if (LYNX) {
        int ls = sx_px(A, LYNX_PX), gap = sx_px(A, 10);
        XftFont *f = A->font_heading ? A->font_heading : A->font;
        int fh = sx_font_height(f), tw = sx_text_width(A, f, "slynx");
        int ly = py - sx_px(A, 32) - fh - gap - ls;
        sx_image_draw(c, LYNX, (w->w - ls) / 2, ly, ls, ls);
        sx_text(c, f, &t->accent, (w->w - tw) / 2, ly + ls + gap, "slynx");
    }
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pw = sx_px(A, 360), ph = panel_height(), pad = sx_px(A, 20);
    int px = (w->w - pw) / 2, py = (w->h - ph) / 2, ch = sx_control_height(A);
    int lh = sx_font_height(A->font_small) + 2;
    sx_widget_place(FIELD, px + pad, py + pad, pw - 2 * pad, ch);
    sx_widget_place(SAY, px + pad, py + pad + ch + sx_px(A, 10), pw - 2 * pad, lh);
    sx_widget_place(CAPS, px + pad, py + pad + ch + sx_px(A, 16) + lh, pw - 2 * pad, lh);
}

/* keyboard and mouse to us, the mouse kept inside our window */
static int take(void)
{
    int k = XGrabKeyboard(A->dpy, W->win, True, GrabModeAsync, GrabModeAsync, CurrentTime);
    int p = XGrabPointer(A->dpy, W->win, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                         GrabModeAsync, GrabModeAsync, W->win, None, CurrentTime);
    return k == GrabSuccess && p == GrabSuccess;
}

/* another program may hold them for a moment (a menu): tried again for 2 seconds. Still not ours:
 * no lock picture over a screen whose keys go elsewhere: slynxlock says so and ends (slynx-power
 * tries again). Locked: _SLYNX_LOCKED (our pid) on the root window, which slynx-power waits for
 * before the computer sleeps */
static void grab(SxApp *app, void *data)
{
    (void) app; (void) data;
    static int tries;
    GRABBED = take();
    if (!GRABBED) {
        if (++tries >= 20) {
            fprintf(stderr, "slynxlock: another program holds the keyboard or the mouse: not locked\n");
            exit(3);
        }
        sx_after(A, 100, grab, NULL);
        return;
    }
    long pid = (long) getpid();
    XChangeProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &pid, 1);
    XFlush(A->dpy);
    sx_window_focus(W, FIELD);
}

/* held, every quarter second: the toolkit takes the pointer again when the window maps (without
 * keeping it inside), and whatever else happened, it is ours and kept in again within 250 ms */
static void keep(SxApp *app, void *data)
{
    (void) data;
    if (GRABBED)
        take();
    sx_after(app, 250, keep, NULL);
}

/* the lock's window ends only by the right password: not by a click outside it, not by a "please
 * close" (WM_DELETE_WINDOW) any program can send */
static void stay(SxWindow *w, void *data)
{
    (void) w; (void) data;
}

/* keys first come here: Escape would close a popup window like this one, so it only clears the
 * field. Nothing but the right password ends slynxlock. */
static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) state; (void) data;
    if (ks == XK_Escape) {
        sx_entry_set(FIELD, "");
        sx_label_set(SAY, "");
        return 1;
    }
    return 0;
}

/* Caps Lock on: it says so (a password typed in capitals is the usual wrong one) */
static void caps_check(SxApp *app, void *data)
{
    (void) data;
    XkbStateRec st;
    int on = XkbGetState(app->dpy, XkbUseCoreKbd, &st) == Success && (st.locked_mods & LockMask);
    static int was = -1;
    if (on != was) {
        sx_label_set(CAPS, on ? _("CAPS LOCK IZ ON. Y U SHOUT?") : "");
        was = on;
    }
    sx_after(app, 250, caps_check, NULL);
}

/* stay on top of everything, even windows that come later; the screen grows (a monitor, RandR):
 * the window with it, so there is no "outside" to click */
static void on_other(SxApp *app, XEvent *ev, void *data)
{
    (void) app; (void) data;
    if (ev->type == ConfigureNotify && ev->xconfigure.window == A->root) {
        XMoveResizeWindow(A->dpy, W->win, 0, 0, (unsigned) ev->xconfigure.width, (unsigned) ev->xconfigure.height);
        return;
    }
    if (ev->type == MapNotify || ev->type == ConfigureNotify)
        XRaiseWindow(A->dpy, W->win);
}

static void desk_picture(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XROOTPMAP_ID", False), 0, 1, False, XA_PIXMAP,
                           &type, &format, &n, &after, &data) == Success && data && n == 1) {
        Pixmap pix = *(Pixmap *) data;
        DESK = XRenderCreatePicture(A->dpy, pix, A->format, 0, NULL);
    }
    if (data)
        XFree(data);
}

int main(void)
{
    struct passwd *pw = getpwuid(getuid());
    if (!pw) {
        fprintf(stderr, "slynxlock: who are you?\n");
        return 1;
    }
    snprintf(USER, sizeof USER, "%s", pw->pw_name);
    A = sx_open();
    if (!A) {
        fprintf(stderr, "slynxlock: no X display\n");
        return 1;
    }
    desk_picture();
    int sw = DisplayWidth(A->dpy, DefaultScreen(A->dpy)), sh = DisplayHeight(A->dpy, DefaultScreen(A->dpy));
    W = sx_popup_new(A, 0, 0, sw, sh, paint, NULL, NULL);
    LYNX = sx_icon_load(A, "slynx", sx_px(A, LYNX_PX));   /* the lynx in the theme's colours */
    FIELD = sx_entry_new(W, "", _("PASSWERD PLZ"));
    sx_entry_secret(FIELD, 1);
    sx_widget_on_change(FIELD, on_enter, NULL);
    SAY = sx_label_new(W, "", SX_LABEL_DIM);
    CAPS = sx_label_new(W, "", SX_LABEL_NORMAL);
    W->layout = layout;
    W->on_key = on_key;
    W->on_outside = stay;
    W->on_close = stay;
    sx_window_relayout(W);
    XSelectInput(A->dpy, A->root, SubstructureNotifyMask | StructureNotifyMask);
    A->on_other = on_other;
    XMapRaised(A->dpy, W->win);
    XSync(A->dpy, False);
    grab(A, NULL);
    sx_after(A, 250, keep, NULL);
    caps_check(A, NULL);
    sx_main(A);
    return 0;
}
