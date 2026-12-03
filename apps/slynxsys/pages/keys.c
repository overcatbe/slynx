/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Keys: slynx-wm's keys (apps/wm/keys.h has the list and the defaults), one line each:
 * the keys as text ("Ctrl+Alt+T", several with commas, "none") and Set…, which takes the next keys
 * you press. Saved in ~/.config/slynx/keys; slynx-wm takes them at once. The keys that stay as
 * they are come under them. */
#include "../sys.h"
#include "../../wm/keys.h"
#include <string.h>

static SxWidget *FIELD[SLYNX_N_KEYS];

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

/* which other action has this combination too? -1 none */
static int used_by(int self, KeySym ks, unsigned mods)
{
    for (int a = 0; a < SLYNX_N_KEYS; a++) {
        if (a == self || !FIELD[a])
            continue;
        char list[512];
        snprintf(list, sizeof list, "%s", sx_entry_get(FIELD[a]));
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
        sx_entry_set(FIELD[a], "none");
        sx_widget_changed(FIELD[a]);
        sys_status(_("No key for it now; Apply keeps that."));
        capture_end();
        return 1;
    }
    KeySym lower, upper;
    XConvertCase(ks, &lower, &upper);
    unsigned mods = state & SLYNX_KEY_MODS;
    char combo[64], msg[256];
    slynx_key_format(lower, mods, combo, sizeof combo);
    sx_entry_set(FIELD[a], combo);
    sx_widget_changed(FIELD[a]);
    int other = used_by(a, lower, mods);
    if (other >= 0)
        snprintf(msg, sizeof msg, _("%s is also set for \"%s\": the first in the list wins."), combo,
                 _(SLYNX_KEYS[other].name));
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
    snprintf(msg, sizeof msg, _("Press the keys for \"%s\" (Esc: leave it, Backspace: none)."),
             _(SLYNX_KEYS[CAP.which].name));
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
    form_column(f, 1);
    form_heading(f, N_("Always"));
    form_text(f, N_("Alt+Tab, Alt+Shift+Tab: the window before; and back\n"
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
    .words = "keys keyboard shortcuts hotkeys combinations alt f2 run super lock terminal desktop maximise "
             "maximize tile snap half move resize fullscreen window menu log out ctrl alt delete",
    .about = "Which keys do what on the whole desktop.",
    .build = build, .load = form_theme_load, .apply = form_theme_apply,
};
