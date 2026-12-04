/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Keys: slynx-wm's keys (apps/wm/keys.h has the list and the defaults), one line each:
 * the keys as text ("Ctrl+Alt+T", several with commas, "none") and Set…, which takes the next keys
 * you press. Saved in ~/.config/slynx/keys; slynx-wm takes them at once. The keys that stay as
 * they are come under them. Your own: a key and a command each (own-N-key, own-N-cmd), the ones
 * there plus two empty rows (more after Apply), up to SLYNX_MAX_OWN. */
#include "../sys.h"
#include "../../wm/keys.h"
#include <string.h>

static SxWidget *FIELD[SLYNX_N_KEYS];
static SxWidget *OWN_KEY[SLYNX_MAX_OWN], *OWN_CMD[SLYNX_MAX_OWN];

/* the key field a Set… is for: an action's, or your own row's (SLYNX_N_KEYS + row) */
static SxWidget *key_field(int which)
{
    return which < SLYNX_N_KEYS ? FIELD[which] : OWN_KEY[which - SLYNX_N_KEYS];
}

/* ---- Set…: the next keys pressed (the keyboard is ours meanwhile, so even Alt+Tab and Super
 * keys reach us, not slynx-wm) ---- */
static struct {
    SxWindow *win;
    int which;                  /* the action, -1 none */
    int (*old_key)(SxWindow *w, KeySym ks, unsigned state, void *data);
} CAP = { NULL, -1, NULL };

static void capture_end(void)
{
    if (!CAP.win)
        return;
    XUngrabKeyboard(CAP.win->app->dpy, CurrentTime);
    XUngrabPointer(CAP.win->app->dpy, CurrentTime);
    CAP.win->on_key = CAP.old_key;
    CAP.win = NULL;
    CAP.which = -1;
}

/* which other action (or own row: SLYNX_N_KEYS + row) has this combination too? -1 none */
static int used_by(int self, KeySym ks, unsigned mods)
{
    for (int a = 0; a < SLYNX_N_KEYS + SLYNX_MAX_OWN; a++) {
        SxWidget *fw = key_field(a);
        if (a == self || !fw)
            continue;
        char list[512];
        snprintf(list, sizeof list, "%s", sx_entry_get(fw));
        for (char *one = list, *next; one && *one; one = next) {
            next = strchr(one, ',');
            if (next)
                *next++ = 0;
            KeySym k;
            unsigned m;
            if (slynx_key_parse(one, &k, &m) && k == ks && m == mods)
                return a;
        }
    }
    return -1;
}

static int capture_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) data;
    if (slynx_key_is_modifier(ks))
        return 1;                       /* Ctrl, Alt … alone: the rest is still to come */
    int a = CAP.which;
    if (ks == XK_Escape && !(state & SLYNX_KEY_MODS)) {
        sys_status(_("Not changed."));
        capture_end();
        return 1;
    }
    if ((ks == XK_BackSpace || ks == XK_Delete) && !(state & SLYNX_KEY_MODS)) {
        sx_entry_set(key_field(a), a < SLYNX_N_KEYS ? "none" : "");
        sx_widget_changed(key_field(a));
        sys_status(_("No key for it now; Apply keeps that."));
        capture_end();
        return 1;
    }
    KeySym lower, upper;
    XConvertCase(ks, &lower, &upper);
    unsigned mods = state & SLYNX_KEY_MODS;
    char combo[64], msg[256];
    slynx_key_format(lower, mods, combo, sizeof combo);
    sx_entry_set(key_field(a), combo);
    sx_widget_changed(key_field(a));
    int other = used_by(a, lower, mods);
    if (other >= SLYNX_N_KEYS)
        snprintf(msg, sizeof msg, _("%s is also one of your own: the first wins."), combo);
    else if (other >= 0)
        snprintf(msg, sizeof msg, a >= SLYNX_N_KEYS ? _("%s is slynx's for \"%s\" already: that stays.")
                                                     : _("%s is also set for \"%s\": the first in the list wins."),
                 combo, _(SLYNX_KEYS[other].name));
    else if (!mods)
        snprintf(msg, sizeof msg, _("%s alone: no program gets that key any more. Apply keeps it."), combo);
    else
        snprintf(msg, sizeof msg, _("%s; Apply keeps it."), combo);
    sys_status(msg);
    capture_end();
    return 1;
}

static void on_set(SxWidget *b, void *data)
{
    capture_end();
    SxWindow *w = b->win;
    if (XGrabKeyboard(w->app->dpy, w->win, False, GrabModeAsync, GrabModeAsync, CurrentTime) != GrabSuccess) {
        sys_status(_("Another program holds the keyboard; try again."));
        return;
    }
    /* the mouse waits too: the page stays as it is until the keys come (or Escape) */
    XGrabPointer(w->app->dpy, w->win, False, ButtonPressMask | ButtonReleaseMask, GrabModeAsync, GrabModeAsync,
                 None, None, CurrentTime);
    CAP.win = w;
    CAP.which = (int) (long) data;
    CAP.old_key = w->on_key;
    w->on_key = capture_key;
    char msg[256];
    if (CAP.which < SLYNX_N_KEYS)
        snprintf(msg, sizeof msg, _("Press the keys for \"%s\" (Esc: leave it, Backspace: none)."),
                 _(SLYNX_KEYS[CAP.which].name));
    else
        snprintf(msg, sizeof msg, "%s", _("Press the keys for your command (Esc: leave it, Backspace: none)."));
    sys_status(msg);
}

static void on_defaults(SxWidget *b, void *data)
{
    (void) b; (void) data;
    for (int a = 0; a < SLYNX_N_KEYS; a++)
        if (FIELD[a] && strcmp(sx_entry_get(FIELD[a]), SLYNX_KEYS[a].dflt)) {
            sx_entry_set(FIELD[a], SLYNX_KEYS[a].dflt);
            sx_widget_changed(FIELD[a]);
        }
    sys_status(_("The usual keys again; Apply keeps them."));
}

static void build(SysForm *f)
{
    SxWindow *w = form_window(f);
    capture_end();
    form_text(f, N_("Write the keys (Ctrl+Alt+T; several with commas; \"none\" for none) or press Set… "
                    "and then the keys."));
    for (int a = 0; a < SLYNX_N_KEYS; a++) {
        FIELD[a] = form_setting_text_field(f, "keys", SLYNX_KEYS[a].id, N_("none"), SLYNX_KEYS[a].dflt);
        sx_entry_chars(FIELD[a], 18);
        SxWidget *set = sx_button_new(w, _("Set…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(set, on_set, (void *) (long) a);
        SxWidget *line[] = { FIELD[a], set };
        form_line(f, _(SLYNX_KEYS[a].name), line, 2);
    }
    SxWidget *dflt = sx_button_new(w, _("The usual keys"), SX_BUTTON_NORMAL);
    sx_widget_on_change(dflt, on_defaults, NULL);
    form_row(f, NULL, dflt);

    /* your own: a key and a command each; the ones there and two empty rows */
    form_heading(f, N_("Your own"));
    form_text(f, N_("A key and a command, any program or shell line (wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%+). "
                    "A key slynx uses above stays slynx's."));
    int last = 0;
    for (int o = 0; o < SLYNX_MAX_OWN; o++) {
        char k[32];
        snprintf(k, sizeof k, "own-%d-key", o + 1);
        const char *kv = sx_setting_get("keys", k);
        snprintf(k, sizeof k, "own-%d-cmd", o + 1);
        const char *cv = sx_setting_get("keys", k);
        if ((kv && *kv) || (cv && *cv))
            last = o + 1;
    }
    int rows = last + 2 < SLYNX_MAX_OWN ? last + 2 : SLYNX_MAX_OWN;
    for (int o = 0; o < SLYNX_MAX_OWN; o++)
        OWN_KEY[o] = OWN_CMD[o] = NULL;
    for (int o = 0; o < rows; o++) {
        char kk[32], ck[32];
        snprintf(kk, sizeof kk, "own-%d-key", o + 1);
        snprintf(ck, sizeof ck, "own-%d-cmd", o + 1);
        OWN_KEY[o] = form_setting_text_field(f, "keys", kk, N_("keys"), "");
        sx_entry_chars(OWN_KEY[o], 14);
        SxWidget *set = sx_button_new(w, _("Set…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(set, on_set, (void *) (long) (SLYNX_N_KEYS + o));
        OWN_CMD[o] = form_setting_text_field(f, "keys", ck, N_("command"), "");
        SxWidget *line[] = { OWN_KEY[o], set, OWN_CMD[o] };
        form_line_left(f, line, 3);
    }
    form_column(f, 1);
    form_heading(f, N_("Always"));
    form_text(f, N_("Alt+Tab, Alt+Shift+Tab: the window before; held: all of them, with previews\n"
                    "Super alone: slynxcontrol\n"
                    "Print: a picture of the screen; Super+Shift+S: of a part\n"
                    "Ctrl+Alt+← / →, Ctrl+Alt+1 … 8: workspaces; with Shift the window goes along\n"
                    "Ctrl+Alt+Escape: frees a mouse or keyboard someone holds\n"
                    "Ctrl+Alt+F1 … F12: the text consoles (X's own)\n"
                    "Volume, mute, microphone, brightness, touchpad: the keyboard's own keys\n"
                    "Alt + left drag: move; Alt + right drag: resize"));
    form_heading(f, N_("While moving or resizing from the keyboard"));
    form_text(f, N_("The mouse or the arrows (with Shift a pixel at a time); a click or Enter ends it, "
                    "Escape puts it back."));
}

const SysPage page_keys = {
    .area = N_("System"), .name = N_("Keys"), .id = "system/keys",
    .words = "keys keyboard shortcuts hotkeys combinations own custom command volume alt f2 run super lock terminal desktop maximise "
             "maximize tile snap half move resize fullscreen window menu log out ctrl alt delete",
    .about = "Which keys do what on the whole desktop.",
    .build = build, .load = form_theme_load, .apply = form_theme_apply,
};
