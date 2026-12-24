/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* the on-screen keyboard's board (board.h): slynxkbd's and slynxlock's */
#include "board.h"
#include <xkbcommon/xkbcommon.h>
#include <stdio.h>
#include <string.h>

const KeyDef OSK_ROW0[] = {
    { "TLDE", KK_CHAR, 0, 1, NULL }, { "AE01", KK_CHAR, 0, 1, NULL }, { "AE02", KK_CHAR, 0, 1, NULL },
    { "AE03", KK_CHAR, 0, 1, NULL }, { "AE04", KK_CHAR, 0, 1, NULL }, { "AE05", KK_CHAR, 0, 1, NULL },
    { "AE06", KK_CHAR, 0, 1, NULL }, { "AE07", KK_CHAR, 0, 1, NULL }, { "AE08", KK_CHAR, 0, 1, NULL },
    { "AE09", KK_CHAR, 0, 1, NULL }, { "AE10", KK_CHAR, 0, 1, NULL }, { "AE11", KK_CHAR, 0, 1, NULL },
    { "AE12", KK_CHAR, 0, 1, NULL }, { "BKSP", KK_FIXED, 0, 2, "⌫" }, { NULL, 0, 0, 0, NULL } };
const KeyDef OSK_ROW1[] = {
    { "TAB", KK_FIXED, 0, 1.5, "Tab" }, { "AD01", KK_CHAR, 0, 1, NULL }, { "AD02", KK_CHAR, 0, 1, NULL },
    { "AD03", KK_CHAR, 0, 1, NULL }, { "AD04", KK_CHAR, 0, 1, NULL }, { "AD05", KK_CHAR, 0, 1, NULL },
    { "AD06", KK_CHAR, 0, 1, NULL }, { "AD07", KK_CHAR, 0, 1, NULL }, { "AD08", KK_CHAR, 0, 1, NULL },
    { "AD09", KK_CHAR, 0, 1, NULL }, { "AD10", KK_CHAR, 0, 1, NULL }, { "AD11", KK_CHAR, 0, 1, NULL },
    { "AD12", KK_CHAR, 0, 1, NULL }, { "BKSL", KK_CHAR, 0, 1.5, NULL }, { NULL, 0, 0, 0, NULL } };
const KeyDef OSK_ROW2[] = {
    { "CAPS", KK_FIXED, 0, 1.75, "Caps" }, { "AC01", KK_CHAR, 0, 1, NULL }, { "AC02", KK_CHAR, 0, 1, NULL },
    { "AC03", KK_CHAR, 0, 1, NULL }, { "AC04", KK_CHAR, 0, 1, NULL }, { "AC05", KK_CHAR, 0, 1, NULL },
    { "AC06", KK_CHAR, 0, 1, NULL }, { "AC07", KK_CHAR, 0, 1, NULL }, { "AC08", KK_CHAR, 0, 1, NULL },
    { "AC09", KK_CHAR, 0, 1, NULL }, { "AC10", KK_CHAR, 0, 1, NULL }, { "AC11", KK_CHAR, 0, 1, NULL },
    { "RTRN", KK_FIXED, 0, 2.25, "⏎" }, { NULL, 0, 0, 0, NULL } };
const KeyDef OSK_ROW3[] = {
    { "LFSH", KK_MOD, M_SHIFT, 1.25, "⇧" }, { "LSGT", KK_CHAR, 0, 1, NULL }, { "AB01", KK_CHAR, 0, 1, NULL },
    { "AB02", KK_CHAR, 0, 1, NULL }, { "AB03", KK_CHAR, 0, 1, NULL }, { "AB04", KK_CHAR, 0, 1, NULL },
    { "AB05", KK_CHAR, 0, 1, NULL }, { "AB06", KK_CHAR, 0, 1, NULL }, { "AB07", KK_CHAR, 0, 1, NULL },
    { "AB08", KK_CHAR, 0, 1, NULL }, { "AB09", KK_CHAR, 0, 1, NULL }, { "AB10", KK_CHAR, 0, 1, NULL },
    { "RTSH", KK_MOD, M_SHIFT, 2.75, "⇧" }, { NULL, 0, 0, 0, NULL } };

#define GAP 3                           /* between keys and rows, pt */
#define PAD 4.5                           /* around them */

void osk_init(OskBoard *b, SxApp *a, const KeyDef *const *rows, int n_rows, int (*usable)(const KeyDef *d))
{
    memset(b, 0, sizeof *b);
    b->a = a;
    b->down = -1;
    b->rows = n_rows;
    b->usable = usable;
    for (int r = 0; r < n_rows; r++)
        for (const KeyDef *k = rows[r]; k->w > 0 && b->n < OSK_MAX_KEYS; k++) {
            b->key[b->n].row = r;
            b->key[b->n++].d = k;
        }
}

/* ---- the keys: X's keycodes by their XKB names ---- */
void osk_keys_find(OskBoard *b)
{
    Display *d = b->a->dpy;
    XkbDescPtr x = XkbGetMap(d, 0, XkbUseCoreKbd);
    if (x && XkbGetNames(d, XkbKeyNamesMask | XkbKeyAliasesMask, x) != Success) {
        XkbFreeKeyboard(x, 0, True);
        x = NULL;
    }
    for (int i = 0; i < b->n; i++) {
        b->key[i].kc = 0;
        const char *nm = b->key[i].d->name;
        if (!nm || !x || !x->names || !x->names->keys)
            continue;
        for (int kc = x->min_key_code; kc <= x->max_key_code; kc++)
            if (!strncmp(x->names->keys[kc].name, nm, XkbKeyNameLength)) {
                b->key[i].kc = (KeyCode) kc;
                break;
            }
        if (!b->key[i].kc && x->names->key_aliases)  /* an alias (a keyboard of another kind) */
            for (int a = 0; a < x->names->num_key_aliases; a++)
                if (!strncmp(x->names->key_aliases[a].alias, nm, XkbKeyNameLength))
                    for (int kc = x->min_key_code; kc <= x->max_key_code; kc++)
                        if (!strncmp(x->names->keys[kc].name, x->names->key_aliases[a].real, XkbKeyNameLength)) {
                            b->key[i].kc = (KeyCode) kc;
                            break;
                        }
    }
    if (x)
        XkbFreeKeyboard(x, 0, True);
}

void osk_state_read(OskBoard *b)
{
    XkbStateRec st;
    if (XkbGetState(b->a->dpy, XkbUseCoreKbd, &st) == Success) {
        b->group = st.group;
        b->caps = !!(st.locked_mods & LockMask);
    }
}

double osk_row_pt(const char *size)
{
    return size && !strcmp(size, "small") ? 28.5 : size && !strcmp(size, "large") ? 43.5 : 34.5;
}

double osk_height(const OskBoard *b, double row)
{
    return row * b->rows + (b->rows - 1) * GAP + 2 * PAD;
}

/* ---- what a key types and shows: with the sticky Shift / AltGr, Caps Lock and the layout in use ---- */
KeySym osk_keysym(const OskBoard *b, const OskKey *k)
{
    if (k->d->kind != KK_CHAR || !k->kc)
        return NoSymbol;
    unsigned mods = (b->mods[M_SHIFT] ? ShiftMask : 0) | (b->caps ? LockMask : 0);
    if (b->mods[M_ALTGR])
        mods |= XkbKeysymToModifiers(b->a->dpy, XK_ISO_Level3_Shift);
    unsigned rtrn;
    KeySym ks = NoSymbol;
    if (!XkbLookupKeySym(b->a->dpy, k->kc, XkbBuildCoreState(mods, b->group), &rtrn, &ks))
        return NoSymbol;
    return ks;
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

void osk_label(const OskBoard *b, const OskKey *k, char *out, size_t n)
{
    *out = 0;
    if (k->d->kind != KK_CHAR) {
        snprintf(out, n, "%s", k->d->label ? k->d->label : "");
        return;
    }
    KeySym ks = osk_keysym(b, k);
    if (ks == NoSymbol)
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

/* ---- where each key sits ---- */
void osk_layout(OskBoard *b, int w, int h)
{
    SxApp *a = b->a;
    int gap = sx_pt_fixed(a, GAP), pad = sx_pt_fixed(a, PAD);
    int rh = (h - 2 * pad - (b->rows - 1) * gap) / b->rows;
    /* a key at most 1.6 times as wide as it is tall: a wide monitor gets a board in the middle */
    double unit = (w - 2 * pad) / OSK_ROW_UNITS;
    if (unit > rh * 1.6)
        unit = rh * 1.6;
    int left = (int) ((w - unit * OSK_ROW_UNITS) / 2);
    double x = left;
    for (int i = 0; i < b->n; i++) {
        OskKey *k = &b->key[i];
        const KeyDef *d = k->d;
        if (i && k->row != b->key[i - 1].row)
            x = left;                   /* a new row */
        k->x = (int) x + gap / 2;
        k->w = (int) (x + d->w * unit) - (int) x - gap;
        k->y = pad + k->row * (rh + gap);
        k->h = rh;
        x += d->w * unit;
    }
}

static int shown(const OskBoard *b, const OskKey *k)
{
    return (k->kc || k->d->kind == KK_HIDE) && (!b->usable || b->usable(k->d));
}

int osk_key_at(const OskBoard *b, int x, int y)
{
    for (int i = 0; i < b->n; i++) {
        const OskKey *k = &b->key[i];
        if (shown(b, k) && x >= k->x && x < k->x + k->w && y >= k->y && y < k->y + k->h)
            return i;
    }
    return -1;
}

/* ---- its picture: the sidebar's colour with a line on top, each key a button ---- */
void osk_paint(const OskBoard *b, SxCanvas *c, int x, int y, int w, int h)
{
    SxApp *a = b->a;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->sidebar, x, y, w, h);
    sx_fill(c, &t->border, x, y, w, sx_pt(a, 0.75) > 0 ? sx_pt(a, 0.75) : 1);
    XftFont *big = a->font, *small = a->font_small ? a->font_small : a->font;
    for (int i = 0; i < b->n; i++) {
        const OskKey *k = &b->key[i];
        if (!shown(b, k))
            continue;                   /* not on this keyboard (no <> key on a US one), or of no use here */
        int on = (k->d->kind == KK_MOD && b->mods[k->d->mod]) || (k->d->name && !strcmp(k->d->name, "CAPS") && b->caps);
        int locked = k->d->kind == KK_MOD && b->mods[k->d->mod] == 2;
        XftColor fill = on ? t->accent : t->surface;
        if (i == b->down)               /* held: darker or lighter, as a pressed button */
            sx_color_mix(a, on ? &t->accent : &t->surface, &t->fg, t->pressed, &fill);
        sx_rrect_border(c, &fill, &t->border, x + k->x, y + k->y, k->w, k->h, sx_line_px(a, t->radius), 1);
        if (locked)                     /* locked: a line under it, besides the colour */
            sx_fill(c, &t->accent_text, x + k->x + k->w / 4, y + k->y + k->h - sx_pt_fixed(a, 3.75), k->w / 2, sx_pt_fixed(a, 1.5));
        char lab[64];
        osk_label(b, k, lab, sizeof lab);
        if (!*lab)
            continue;
        XftFont *f = k->d->kind == KK_CHAR || strlen(lab) <= 3 ? big : small;
        const XftColor *ink = on ? &t->accent_text : &t->fg;
        int tw = sx_text_width(a, f, lab), th = sx_font_height(f);
        sx_text(c, f, ink, x + k->x + (k->w - tw) / 2, y + k->y + (k->h - th) / 2, lab);
    }
}
