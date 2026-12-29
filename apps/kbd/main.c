/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxkbd: the on-screen keyboard.
 *
 * A dock along the bottom of the main monitor (above a bar there that keeps its room), in the
 * theme's colours, that never takes the focus: a key goes, through XTest, to the window you type
 * in, as if pressed on the real keyboard. So the layout in use is X's own: the keys show what
 * they type now (us, Greek, an own one from ~/.config/xkb), and change with it.
 *
 * Shift, Ctrl, Alt, AltGr and Super are sticky: a tap holds one for the next key, a second tap
 * locks it, a third lets go. A key held down repeats (X's own repeat). Caps Lock is the real one.
 *
 * Off unless switched on (slynxsys → Programs → slynxkbd: ~/.config/slynx/osk, enabled = yes).
 * One at a time: started while one shows, it closes that one (slynxbar's button, slynxhandle's
 * swipe up and the ⌄ key all toggle). Switched off in slynxsys, it leaves by itself. */
#include "board.h"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define P "osk"                         /* its settings: ~/.config/slynx/osk */

/* the four shared rows, then its own: hide, Ctrl, Super, Alt, space, AltGr, Esc and the arrows */
static const KeyDef ROW4[] = {
    { NULL, KK_HIDE, 0, 1, "⌄" }, { "LCTL", KK_MOD, M_CTRL, 1.25, "Ctrl" }, { "LWIN", KK_MOD, M_SUPER, 1, "◆" },
    { "LALT", KK_MOD, M_ALT, 1.25, "Alt" }, { "SPCE", KK_FIXED, 0, 4.25, "" },
    { "RALT", KK_MOD, M_ALTGR, 1.25, "AltGr" }, { "ESC", KK_FIXED, 0, 1, "Esc" }, { "LEFT", KK_FIXED, 0, 1, "←" },
    { "UP", KK_FIXED, 0, 1, "↑" }, { "DOWN", KK_FIXED, 0, 1, "↓" }, { "RGHT", KK_FIXED, 0, 1, "→" },
    { NULL, -1, 0, 0, NULL } };
static const KeyDef *const ROWS[] = { OSK_ROW0, OSK_ROW1, OSK_ROW2, OSK_ROW3, ROW4 };
#define N_ROWS 5

static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *pad;
    OskBoard b;
    KeyCode mod_kc[N_MODS];             /* the key each is pressed with */
    int sent;                           /* the key held went to X (a press waiting for its release) */
    int xkb_event;
    int bx, by, bw, bh;                 /* the window, on the screen */
} K;

static Atom atom(const char *name)
{
    return XInternAtom(K.a->dpy, name, False);
}

/* ---- the keys: X's keycodes, and the ones the sticky modifiers are pressed with ---- */
static void keys_find(void)
{
    osk_keys_find(&K.b);
    static const char *const MOD_KEY[N_MODS] = { "LFSH", "LCTL", "LALT", "RALT", "LWIN" };
    for (int m = 0; m < N_MODS; m++) {
        K.mod_kc[m] = 0;
        for (int i = 0; i < K.b.n; i++)
            if (K.b.key[i].d->name && !strcmp(K.b.key[i].d->name, MOD_KEY[m]))
                K.mod_kc[m] = K.b.key[i].kc;
    }
}

/* ---- sending: the held modifiers down, the key, then up again (X's own repeat while held) ---- */
static void mods_send(int down)
{
    for (int m = down ? 0 : N_MODS - 1; down ? m < N_MODS : m >= 0; m += down ? 1 : -1)
        if (K.b.mods[m] && K.mod_kc[m])
            XTestFakeKeyEvent(K.a->dpy, K.mod_kc[m], down, CurrentTime);
}

static void key_down(int i)
{
    mods_send(1);
    XTestFakeKeyEvent(K.a->dpy, K.b.key[i].kc, True, CurrentTime);
    XFlush(K.a->dpy);
    K.sent = 1;
}

static void key_up(int i)
{
    if (!K.sent)
        return;
    K.sent = 0;
    XTestFakeKeyEvent(K.a->dpy, K.b.key[i].kc, False, CurrentTime);
    mods_send(0);
    for (int m = 0; m < N_MODS; m++)    /* the ones for one key are used */
        if (K.b.mods[m] == 1)
            K.b.mods[m] = 0;
    XFlush(K.a->dpy);
}

/* ---- the board: one widget, every key drawn and hit by it ---- */
static void pad_paint(SxWidget *w, SxCanvas *c)
{
    osk_paint(&K.b, c, w->x, w->y, w->w, w->h);
}

static void pad_press(SxWidget *w, int x, int y, int button)
{
    (void) button;                      /* a long-press (touch: the right button) is a press too */
    int i = osk_key_at(&K.b, x, y);
    if (i < 0)
        return;
    const KeyDef *d = K.b.key[i].d;
    if (d->kind == KK_HIDE) {
        K.a->quit = 1;
        return;
    }
    if (d->kind == KK_MOD) {            /* off → for the next key → locked → off */
        K.b.mods[d->mod] = (K.b.mods[d->mod] + 1) % 3;
        sx_widget_redraw(w);
        return;
    }
    K.b.down = i;
    key_down(i);
    sx_widget_redraw(w);
}

static void pad_release(SxWidget *w, int x, int y, int inside)
{
    (void) x;
    (void) y;
    (void) inside;
    if (K.b.down < 0)
        return;
    key_up(K.b.down);
    K.b.down = -1;
    osk_state_read(&K.b);                       /* Caps Lock may have changed */
    sx_widget_redraw(w);
}

static const SxClass PAD = { .name = "osk", .paint = pad_paint, .press = pad_press, .release = pad_release };

static void layout(SxWindow *win, void *data)
{
    (void) data;
    if (!K.pad)
        return;
    sx_widget_place(K.pad, 0, 0, win->w, win->h);
    osk_layout(&K.b, win->w, win->h);
}

static void win_paint(SxWindow *win, SxCanvas *c, void *data)
{
    (void) win;
    (void) c;
    (void) data;
}

/* ---- where: along the bottom of the main monitor, above a bar there that keeps its room ---- */
static int height(void)
{
    return sx_pt_fixed(K.a, osk_height(&K.b, osk_row_pt(sx_setting_get(P, "size"))));
}

/* how much a bar keeps at the screen's bottom along the main monitor (its own strut), 0 none */
static long bar_room(int mx, int mw)
{
    long most = 0;
    for (int n = 1; n <= 4; n++) {
        char sel[32];
        snprintf(sel, sizeof sel, "_SLYNXBAR_S%d", n);
        Window bw = XGetSelectionOwner(K.a->dpy, atom(sel));
        if (bw == None)
            continue;
        XSelectInput(K.a->dpy, bw, PropertyChangeMask);     /* its room changes: placed again */
        Atom type;
        int fmt;
        unsigned long cnt, after;
        unsigned char *data = NULL;
        if (XGetWindowProperty(K.a->dpy, bw, atom("_NET_WM_STRUT_PARTIAL"), 0, 12, False, XA_CARDINAL, &type, &fmt,
                               &cnt, &after, &data) == Success && data && cnt >= 12 && fmt == 32) {
            long *v = (long *) data;
            if (v[3] > most && v[10] < mx + mw && v[11] >= mx)
                most = v[3];
        }
        if (data)
            XFree(data);
    }
    return most;
}

static void place(void)
{
    int sh = DisplayHeight(K.a->dpy, K.a->screen);
    int mx, my, mw, mh;
    sx_main_monitor(K.a, &mx, &my, &mw, &mh);
    long below = sh - (my + mh), bar = bar_room(mx, mw);
    if (bar > below)
        below = bar;
    K.bw = mw, K.bh = height();
    K.bx = mx, K.by = (int) (sh - below) - K.bh;
    sx_window_move(K.win, K.bx, K.by, K.bw, K.bh);
    if (K.win->w != K.bw || K.win->h != K.bh) {
        K.win->w = K.bw;
        K.win->h = K.bh;
        sx_window_relayout(K.win);
    }
    /* the room it keeps (from the screen's bottom, along the main monitor): windows move up */
    long strut[12] = { 0 };
    strut[3] = sh - K.by, strut[10] = mx, strut[11] = mx + mw - 1;
    XChangeProperty(K.a->dpy, K.win->win, atom("_NET_WM_STRUT_PARTIAL"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) strut, 12);
    XChangeProperty(K.a->dpy, K.win->win, atom("_NET_WM_STRUT"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) strut, 4);
    long top = K.by;                    /* slynxhandle sits above it (gone with us) */
    XChangeProperty(K.a->dpy, K.a->root, atom("_SLYNX_OSK_TOP"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &top, 1);
}

/* ---- what changes around it ---- */
static void on_other(SxApp *a, XEvent *ev, void *data)
{
    (void) a;
    (void) data;
    if (K.xkb_event && ev->type == K.xkb_event) {
        XkbEvent *x = (XkbEvent *) ev;
        if (x->any.xkb_type == XkbMapNotify || x->any.xkb_type == XkbNewKeyboardNotify) {
            if (x->any.xkb_type == XkbMapNotify)
                XkbRefreshKeyboardMapping(&x->map);
            keys_find();                /* another layout loaded (setxkbmap): the keys anew */
        }
        osk_state_read(&K.b);
        sx_widget_redraw(K.pad);
        return;
    }
    if (ev->type == PropertyNotify && (ev->xproperty.atom == atom("_SLYNX_MONITORS") ||
                                       ev->xproperty.atom == atom("_NET_WM_STRUT_PARTIAL"))) {
        if (ev->xproperty.window != K.win->win)
            place();                    /* the monitors, or a bar's room */
    }
}

/* to our own window: started again while shown (a toggle), it closes */
static void on_xevent(SxWindow *w, XEvent *ev, void *data)
{
    (void) data;
    if (ev->type == ClientMessage && ev->xclient.message_type == atom("_SLYNX_OSK_CLOSE"))
        w->app->quit = 1;
}

static void on_settings(SxApp *a, const char *prog, void *data)
{
    (void) data;
    if (strcmp(prog, P))
        return;
    if (!sx_setting_bool(P, "enabled", 0)) {
        a->quit = 1;                    /* switched off: gone */
        return;
    }
    place();                            /* the size may have changed */
}

static void on_theme(SxApp *a, void *data)
{
    (void) a;
    (void) data;
    place();                            /* the scale may have changed */
    sx_widget_redraw(K.pad);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxkbd"))
        return 0;
    K.a = sx_open();
    if (!K.a)
        return 1;
    if (!sx_setting_bool(P, "enabled", 0))
        return 0;                       /* not switched on: nothing */
    Display *d = K.a->dpy;
    int op, ev, er, maj = 1, min = 0;
    if (!XTestQueryExtension(d, &ev, &er, &maj, &min)) {
        fprintf(stderr, "slynxkbd: this X has no XTest: keys can't be sent\n");
        return 1;
    }
    Atom me = atom("_SLYNX_OSK");
    Window other = XGetSelectionOwner(d, me);
    if (other != None) {                /* one shows: this was a toggle, it closes */
        XEvent ce = { .xclient = { .type = ClientMessage, .window = other, .message_type = atom("_SLYNX_OSK_CLOSE"),
                                   .format = 32 } };
        XSendEvent(d, other, False, NoEventMask, &ce);
        XFlush(d);
        return 0;
    }
    osk_init(&K.b, K.a, ROWS, N_ROWS, NULL);
    keys_find();
    osk_state_read(&K.b);
    maj = XkbMajorVersion, min = XkbMinorVersion;
    if (XkbQueryExtension(d, &op, &K.xkb_event, &er, &maj, &min))
        XkbSelectEvents(d, XkbUseCoreKbd, XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask,
                        XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask);
    else
        K.xkb_event = 0;

    /* a dock before anyone sees it (slynx-wm frames no dock), never focused: keys go elsewhere */
    int mx, my, mw, mh;
    sx_main_monitor(K.a, &mx, &my, &mw, &mh);
    K.win = sx_window_new_hidden(K.a, "slynxkbd", sx_to_pt(K.a, mw), sx_to_pt(K.a, height()), 7.5, 7.5, win_paint,
                                 layout, NULL);
    if (!K.win)
        return 1;
    XSetSelectionOwner(d, me, K.win->win, CurrentTime);
    Atom dock = atom("_NET_WM_WINDOW_TYPE_DOCK");
    XChangeProperty(d, K.win->win, atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, PropModeReplace, (unsigned char *) &dock, 1);
    XWMHints *hints = XAllocWMHints();
    if (hints) {
        hints->flags = InputHint;
        hints->input = False;
        XSetWMHints(d, K.win->win, hints);
        XFree(hints);
    }
    K.pad = calloc(1, sizeof *K.pad);
    K.pad->cls = &PAD;
    K.pad->visible = 1;
    sx_window_add(K.win, K.pad);
    sx_window_relayout(K.win);          /* the board laid out now (place() only does when the size changes) */
    K.win->on_xevent = on_xevent;
    K.a->on_other = on_other;
    K.a->on_settings = on_settings;
    K.a->on_theme = on_theme;
    XWindowAttributes ra;               /* _SLYNX_MONITORS (slynx-wm): added to what libslynx asked */
    if (XGetWindowAttributes(d, K.a->root, &ra))
        XSelectInput(d, K.a->root, ra.your_event_mask | PropertyChangeMask);
    place();
    XMapRaised(d, K.win->win);
    sx_main(K.a);
    if (K.b.down >= 0)                  /* never a key left down */
        key_up(K.b.down);
    for (int m = 0; m < N_MODS; m++)
        K.b.mods[m] = 0;
    XDeleteProperty(d, K.a->root, atom("_SLYNX_OSK_TOP"));
    XFlush(d);
    sx_close(K.a);
    return 0;
}
