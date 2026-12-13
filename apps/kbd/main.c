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
#include "slynx.h"
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <xkbcommon/xkbcommon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define P "osk"                         /* its settings: ~/.config/slynx/osk */

enum { KK_CHAR, KK_FIXED, KK_MOD, KK_HIDE };
enum { M_SHIFT, M_CTRL, M_ALT, M_ALTGR, M_SUPER, N_MODS };

typedef struct {
    const char *name;                   /* the XKB key name (evdev): what is pressed */
    int kind;                           /* KK_* */
    int mod;                            /* KK_MOD: which */
    double w;                           /* in key widths */
    const char *label;                  /* KK_FIXED / KK_MOD / KK_HIDE: shown as on a real keyboard; else X's */
} KeyDef;

/* five rows of 15 widths: a 105-key board's letters, with the ISO key (<>, LSGT) by left Shift */
static const KeyDef ROW0[] = {
    { "TLDE", KK_CHAR, 0, 1, NULL }, { "AE01", KK_CHAR, 0, 1, NULL }, { "AE02", KK_CHAR, 0, 1, NULL },
    { "AE03", KK_CHAR, 0, 1, NULL }, { "AE04", KK_CHAR, 0, 1, NULL }, { "AE05", KK_CHAR, 0, 1, NULL },
    { "AE06", KK_CHAR, 0, 1, NULL }, { "AE07", KK_CHAR, 0, 1, NULL }, { "AE08", KK_CHAR, 0, 1, NULL },
    { "AE09", KK_CHAR, 0, 1, NULL }, { "AE10", KK_CHAR, 0, 1, NULL }, { "AE11", KK_CHAR, 0, 1, NULL },
    { "AE12", KK_CHAR, 0, 1, NULL }, { "BKSP", KK_FIXED, 0, 2, "⌫" }, { NULL, 0, 0, 0, NULL } };
static const KeyDef ROW1[] = {
    { "TAB", KK_FIXED, 0, 1.5, "Tab" }, { "AD01", KK_CHAR, 0, 1, NULL }, { "AD02", KK_CHAR, 0, 1, NULL },
    { "AD03", KK_CHAR, 0, 1, NULL }, { "AD04", KK_CHAR, 0, 1, NULL }, { "AD05", KK_CHAR, 0, 1, NULL },
    { "AD06", KK_CHAR, 0, 1, NULL }, { "AD07", KK_CHAR, 0, 1, NULL }, { "AD08", KK_CHAR, 0, 1, NULL },
    { "AD09", KK_CHAR, 0, 1, NULL }, { "AD10", KK_CHAR, 0, 1, NULL }, { "AD11", KK_CHAR, 0, 1, NULL },
    { "AD12", KK_CHAR, 0, 1, NULL }, { "BKSL", KK_CHAR, 0, 1.5, NULL }, { NULL, 0, 0, 0, NULL } };
static const KeyDef ROW2[] = {
    { "CAPS", KK_FIXED, 0, 1.75, "Caps" }, { "AC01", KK_CHAR, 0, 1, NULL }, { "AC02", KK_CHAR, 0, 1, NULL },
    { "AC03", KK_CHAR, 0, 1, NULL }, { "AC04", KK_CHAR, 0, 1, NULL }, { "AC05", KK_CHAR, 0, 1, NULL },
    { "AC06", KK_CHAR, 0, 1, NULL }, { "AC07", KK_CHAR, 0, 1, NULL }, { "AC08", KK_CHAR, 0, 1, NULL },
    { "AC09", KK_CHAR, 0, 1, NULL }, { "AC10", KK_CHAR, 0, 1, NULL }, { "AC11", KK_CHAR, 0, 1, NULL },
    { "RTRN", KK_FIXED, 0, 2.25, "⏎" }, { NULL, 0, 0, 0, NULL } };
static const KeyDef ROW3[] = {
    { "LFSH", KK_MOD, M_SHIFT, 1.25, "⇧" }, { "LSGT", KK_CHAR, 0, 1, NULL }, { "AB01", KK_CHAR, 0, 1, NULL },
    { "AB02", KK_CHAR, 0, 1, NULL }, { "AB03", KK_CHAR, 0, 1, NULL }, { "AB04", KK_CHAR, 0, 1, NULL },
    { "AB05", KK_CHAR, 0, 1, NULL }, { "AB06", KK_CHAR, 0, 1, NULL }, { "AB07", KK_CHAR, 0, 1, NULL },
    { "AB08", KK_CHAR, 0, 1, NULL }, { "AB09", KK_CHAR, 0, 1, NULL }, { "AB10", KK_CHAR, 0, 1, NULL },
    { "RTSH", KK_MOD, M_SHIFT, 2.75, "⇧" }, { NULL, 0, 0, 0, NULL } };
static const KeyDef ROW4[] = {
    { NULL, KK_HIDE, 0, 1, "⌄" }, { "LCTL", KK_MOD, M_CTRL, 1.25, "Ctrl" }, { "LWIN", KK_MOD, M_SUPER, 1, "◆" },
    { "LALT", KK_MOD, M_ALT, 1.25, "Alt" }, { "SPCE", KK_FIXED, 0, 4.25, "" },
    { "RALT", KK_MOD, M_ALTGR, 1.25, "AltGr" }, { "ESC", KK_FIXED, 0, 1, "Esc" }, { "LEFT", KK_FIXED, 0, 1, "←" },
    { "UP", KK_FIXED, 0, 1, "↑" }, { "DOWN", KK_FIXED, 0, 1, "↓" }, { "RGHT", KK_FIXED, 0, 1, "→" },
    { NULL, -1, 0, 0, NULL } };
static const KeyDef *const ROWS[] = { ROW0, ROW1, ROW2, ROW3, ROW4 };
#define N_ROWS 5
#define ROW_UNITS 15.0

typedef struct {
    const KeyDef *d;
    KeyCode kc;                         /* 0: this keyboard has no such key (it isn't drawn) */
    int x, y, w, h;                     /* in the window */
} Key;

#define MAX_KEYS 80
static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *pad;
    Key key[MAX_KEYS];
    int n;
    int mods[N_MODS];                   /* 0 off, 1 for the next key, 2 locked */
    KeyCode mod_kc[N_MODS];             /* the key each is pressed with */
    int down;                           /* the key held down (its index), -1 none */
    int sent;                           /* that one went to X (a press waiting for its release) */
    int group, caps;                    /* X's layout in use, Caps Lock on */
    int xkb_event;
    int bx, by, bw, bh;                 /* the window, on the screen */
} K = { .down = -1 };

static Atom atom(const char *name)
{
    return XInternAtom(K.a->dpy, name, False);
}

/* ---- the keys: X's keycodes by their XKB names, and what each types now ---- */
static void keys_find(void)
{
    Display *d = K.a->dpy;
    XkbDescPtr x = XkbGetMap(d, 0, XkbUseCoreKbd);
    if (x && XkbGetNames(d, XkbKeyNamesMask | XkbKeyAliasesMask, x) != Success) {
        XkbFreeKeyboard(x, 0, True);
        x = NULL;
    }
    for (int i = 0; i < K.n; i++) {
        K.key[i].kc = 0;
        const char *nm = K.key[i].d->name;
        if (!nm || !x || !x->names || !x->names->keys)
            continue;
        for (int kc = x->min_key_code; kc <= x->max_key_code; kc++)
            if (!strncmp(x->names->keys[kc].name, nm, XkbKeyNameLength)) {
                K.key[i].kc = (KeyCode) kc;
                break;
            }
        if (!K.key[i].kc && x->names->key_aliases)  /* an alias (a keyboard of another kind) */
            for (int a = 0; a < x->names->num_key_aliases; a++)
                if (!strncmp(x->names->key_aliases[a].alias, nm, XkbKeyNameLength))
                    for (int kc = x->min_key_code; kc <= x->max_key_code; kc++)
                        if (!strncmp(x->names->keys[kc].name, x->names->key_aliases[a].real, XkbKeyNameLength)) {
                            K.key[i].kc = (KeyCode) kc;
                            break;
                        }
    }
    if (x)
        XkbFreeKeyboard(x, 0, True);
    static const char *const MOD_KEY[N_MODS] = { "LFSH", "LCTL", "LALT", "RALT", "LWIN" };
    for (int m = 0; m < N_MODS; m++) {
        K.mod_kc[m] = 0;
        for (int i = 0; i < K.n; i++)
            if (K.key[i].d->name && !strcmp(K.key[i].d->name, MOD_KEY[m]))
                K.mod_kc[m] = K.key[i].kc;
    }
}

static void state_read(void)
{
    XkbStateRec st;
    if (XkbGetState(K.a->dpy, XkbUseCoreKbd, &st) == Success) {
        K.group = st.group;
        K.caps = !!(st.locked_mods & LockMask);
    }
}

/* the dead keys have no character of their own: the accent they put on the next one */
static const char *dead_text(KeySym ks)
{
    static const struct { KeySym ks; const char *t; } D[] = {
        { XK_dead_grave, "`" }, { XK_dead_acute, "´" }, { XK_dead_circumflex, "^" }, { XK_dead_tilde, "~" },
        { XK_dead_diaeresis, "¨" }, { XK_dead_cedilla, "¸" }, { XK_dead_abovering, "°" }, { XK_dead_caron, "ˇ" },
        { XK_dead_macron, "¯" }, { XK_dead_breve, "˘" }, { XK_dead_doubleacute, "˝" }, { XK_dead_ogonek, "˛" },
        { XK_dead_abovedot, "˙" }, { XK_dead_iota, "ͺ" },
    };
    for (size_t i = 0; i < sizeof D / sizeof D[0]; i++)
        if (D[i].ks == ks)
            return D[i].t;
    return NULL;
}

/* what key k types now: with the sticky Shift / AltGr, Caps Lock and the layout in use */
static void label_of(const Key *k, char *out, size_t n)
{
    *out = 0;
    if (k->d->kind != KK_CHAR) {
        snprintf(out, n, "%s", k->d->label ? k->d->label : "");
        return;
    }
    if (!k->kc)
        return;
    unsigned mods = (K.mods[M_SHIFT] ? ShiftMask : 0) | (K.caps ? LockMask : 0);
    if (K.mods[M_ALTGR])
        mods |= XkbKeysymToModifiers(K.a->dpy, XK_ISO_Level3_Shift);
    unsigned rtrn;
    KeySym ks = NoSymbol;
    if (!XkbLookupKeySym(K.a->dpy, k->kc, XkbBuildCoreState(mods, K.group), &rtrn, &ks) || ks == NoSymbol)
        return;
    const char *dead = dead_text(ks);
    if (dead) {
        snprintf(out, n, "%s", dead);
        return;
    }
    char buf[16];
    if (xkb_keysym_to_utf8((xkb_keysym_t) ks, buf, sizeof buf) > 1 && (unsigned char) buf[0] >= 0x20)
        snprintf(out, n, "%s", buf);
}

/* ---- sending: the held modifiers down, the key, then up again (X's own repeat while held) ---- */
static void mods_send(int down)
{
    for (int m = down ? 0 : N_MODS - 1; down ? m < N_MODS : m >= 0; m += down ? 1 : -1)
        if (K.mods[m] && K.mod_kc[m])
            XTestFakeKeyEvent(K.a->dpy, K.mod_kc[m], down, CurrentTime);
}

static void key_down(int i)
{
    mods_send(1);
    XTestFakeKeyEvent(K.a->dpy, K.key[i].kc, True, CurrentTime);
    XFlush(K.a->dpy);
    K.sent = 1;
}

static void key_up(int i)
{
    if (!K.sent)
        return;
    K.sent = 0;
    XTestFakeKeyEvent(K.a->dpy, K.key[i].kc, False, CurrentTime);
    mods_send(0);
    for (int m = 0; m < N_MODS; m++)    /* the ones for one key are used */
        if (K.mods[m] == 1)
            K.mods[m] = 0;
    XFlush(K.a->dpy);
}

/* ---- the board: one widget, every key drawn and hit by it ---- */
static void layout_keys(int w, int h)
{
    int gap = sx_px(K.a, 4), pad = sx_px(K.a, 6);
    int rh = (h - 2 * pad - (N_ROWS - 1) * gap) / N_ROWS;
    /* a key at most 1.6 times as wide as it is tall: a wide monitor gets a board in the middle */
    double unit = (w - 2 * pad) / ROW_UNITS;
    if (unit > rh * 1.6)
        unit = rh * 1.6;
    int left = (int) ((w - unit * ROW_UNITS) / 2);
    int i = 0;
    for (int r = 0; r < N_ROWS; r++) {
        double x = left;
        for (const KeyDef *d = ROWS[r]; d->w > 0; d++, i++) {
            Key *k = &K.key[i];
            k->x = (int) x + gap / 2;
            k->w = (int) (x + d->w * unit) - (int) x - gap;
            k->y = pad + r * (rh + gap);
            k->h = rh;
            x += d->w * unit;
        }
    }
}

static int key_at(int x, int y)
{
    for (int i = 0; i < K.n; i++) {
        const Key *k = &K.key[i];
        if ((k->kc || k->d->kind == KK_HIDE) && x >= k->x && x < k->x + k->w && y >= k->y && y < k->y + k->h)
            return i;
    }
    return -1;
}

static void pad_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = K.a;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->sidebar, w->x, w->y, w->w, w->h);
    sx_fill(c, &t->border, w->x, w->y, w->w, sx_px(a, 1) > 0 ? sx_px(a, 1) : 1);
    XftFont *big = a->font, *small = a->font_small ? a->font_small : a->font;
    for (int i = 0; i < K.n; i++) {
        const Key *k = &K.key[i];
        if (!k->kc && k->d->kind != KK_HIDE)
            continue;                   /* not on this keyboard (no <> key on a US one) */
        int on = (k->d->kind == KK_MOD && K.mods[k->d->mod]) || (k->d->name && !strcmp(k->d->name, "CAPS") && K.caps);
        int locked = k->d->kind == KK_MOD && K.mods[k->d->mod] == 2;
        XftColor fill = on ? t->accent : t->surface;
        if (i == K.down)                /* held: darker or lighter, as a pressed button */
            sx_color_mix(a, on ? &t->accent : &t->surface, &t->fg, t->pressed, &fill);
        sx_rrect_border(c, &fill, &t->border, w->x + k->x, w->y + k->y, k->w, k->h, sx_px(a, t->radius), 1);
        if (locked)                     /* locked: a line under it, besides the colour */
            sx_fill(c, &t->accent_text, w->x + k->x + k->w / 4, w->y + k->y + k->h - sx_px(a, 5), k->w / 2,
                    sx_px(a, 2));
        char lab[64];
        label_of(k, lab, sizeof lab);
        if (!*lab)
            continue;
        XftFont *f = k->d->kind == KK_CHAR || strlen(lab) <= 3 ? big : small;
        const XftColor *ink = on ? &t->accent_text : &t->fg;
        int tw = sx_text_width(a, f, lab), th = sx_font_height(f);
        sx_text(c, f, ink, w->x + k->x + (k->w - tw) / 2, w->y + k->y + (k->h - th) / 2, lab);
    }
}

static void pad_press(SxWidget *w, int x, int y, int button)
{
    (void) button;                      /* a long-press (touch: the right button) is a press too */
    int i = key_at(x, y);
    if (i < 0)
        return;
    const KeyDef *d = K.key[i].d;
    if (d->kind == KK_HIDE) {
        K.a->quit = 1;
        return;
    }
    if (d->kind == KK_MOD) {            /* off → for the next key → locked → off */
        K.mods[d->mod] = (K.mods[d->mod] + 1) % 3;
        sx_widget_redraw(w);
        return;
    }
    K.down = i;
    key_down(i);
    sx_widget_redraw(w);
}

static void pad_release(SxWidget *w, int x, int y, int inside)
{
    (void) x;
    (void) y;
    (void) inside;
    if (K.down < 0)
        return;
    key_up(K.down);
    K.down = -1;
    state_read();                       /* Caps Lock may have changed */
    sx_widget_redraw(w);
}

static const SxClass PAD = { .name = "osk", .paint = pad_paint, .press = pad_press, .release = pad_release };

static void layout(SxWindow *win, void *data)
{
    (void) data;
    if (!K.pad)
        return;
    sx_widget_place(K.pad, 0, 0, win->w, win->h);
    layout_keys(win->w, win->h);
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
    const char *s = sx_setting_get(P, "size");
    int row = s && !strcmp(s, "small") ? 38 : s && !strcmp(s, "large") ? 58 : 46;
    return sx_px(K.a, row * N_ROWS + 4 * 4 + 2 * 6);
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
        state_read();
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

int main(void)
{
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
    for (int r = 0; r < N_ROWS; r++)
        for (const KeyDef *k = ROWS[r]; k->w > 0 && K.n < MAX_KEYS; k++)
            K.key[K.n++].d = k;
    keys_find();
    state_read();
    maj = XkbMajorVersion, min = XkbMinorVersion;
    if (XkbQueryExtension(d, &op, &K.xkb_event, &er, &maj, &min))
        XkbSelectEvents(d, XkbUseCoreKbd, XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask,
                        XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask);
    else
        K.xkb_event = 0;

    /* a dock before anyone sees it (slynx-wm frames no dock), never focused: keys go elsewhere */
    int k1000 = sx_px(K.a, 1000);
    int mx, my, mw, mh;
    sx_main_monitor(K.a, &mx, &my, &mw, &mh);
    K.win = sx_window_new_hidden(K.a, "slynxkbd", mw * 1000 / k1000, height() * 1000 / k1000, 10, 10, win_paint,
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
    if (K.down >= 0)                    /* never a key left down */
        key_up(K.down);
    for (int m = 0; m < N_MODS; m++)
        K.mods[m] = 0;
    XDeleteProperty(d, K.a->root, atom("_SLYNX_OSK_TOP"));
    XFlush(d);
    sx_close(K.a);
    return 0;
}
