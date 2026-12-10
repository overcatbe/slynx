/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx's keys: what slynx-wm does on which key, the same list for slynx-wm and slynxsys → Keys.
 *
 * ~/.config/slynx/keys, one line per action, the keys written as you'd say them, several with
 * commas, "none" for none:
 *
 *   run = Alt+F2
 *   lock = Super+L, Ctrl+Alt+L
 *   desktop = none
 *
 * A line that isn't there: the default below (the keys XFCE, GNOME, KDE and Windows share).
 *
 * Your own: a key and a command, up to SLYNX_MAX_OWN of them (slynxsys → Keys → Your own):
 *
 *   own-1-key = Super+KP_Add
 *   own-1-cmd = wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%+
 *
 * A key slynx's own actions have already stays theirs.
 * Modifiers: Ctrl, Alt, Shift, Super; the key by its X name (F2, T, Escape, Delete, Up, Space). */
#ifndef SLYNX_KEYS_H
#define SLYNX_KEYS_H

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef struct {
    const char *id;                 /* its line in ~/.config/slynx/keys */
    const char *name;               /* what slynxsys shows (N_: translated there) */
    const char *dflt;
} SlynxKey;

#ifndef N_
#define N_(s) s
#endif

static const SlynxKey SLYNX_KEYS[] = {
    { "run",         N_("Run a command"),                    "Alt+F2" },
    { "menu",        N_("Open the menu"),                    "Alt+F1, Ctrl+Escape" },
    /* "Super" here: Super tapped alone (no Super key, a Model M: another key instead) */
    { "control",     N_("Open slynxcontrol"),                "Super" },
    { "terminal",    N_("Open a terminal"),                  "Ctrl+Alt+T" },
    { "files",       N_("Open the file manager"),            "Super+E" },
    { "lock",        N_("Lock the screen"),                  "Super+L, Ctrl+Alt+L" },
    { "session",     N_("Log out, restart, shut down"),      "Ctrl+Alt+Delete" },
    { "tasks",       N_("Open the task manager"),            "Ctrl+Shift+Escape" },
    { "close",       N_("Close the window"),                 "Alt+F4" },
    { "window-menu", N_("The window's menu"),                "Alt+Space" },
    { "desktop",     N_("Show the desktop (and back)"),      "Super+D" },
    { "maximize",    N_("Maximise"),                         "Super+Up" },
    { "restore",     N_("Restore, then minimise"),           "Super+Down" },
    { "left",        N_("Left half of the screen"),          "Super+Left" },
    { "right",       N_("Right half of the screen"),         "Super+Right" },
    { "zone-next",   N_("Next window in the zone's stack"),   "Super+Page_Down" },
    { "zone-prev",   N_("Previous window in the zone's stack"), "Super+Page_Up" },
    { "max-toggle",  N_("Maximise or restore"),              "Alt+F10" },
    { "fullscreen",  N_("Fullscreen or back"),               "Alt+F11" },
    { "move",        N_("Move with the keyboard"),           "Alt+F7" },
    { "resize",      N_("Resize with the keyboard"),         "Alt+F8" },
};
#define SLYNX_N_KEYS ((int) (sizeof SLYNX_KEYS / sizeof SLYNX_KEYS[0]))
#define SLYNX_MAX_OWN 16

#define SLYNX_KEY_MODS (ShiftMask | ControlMask | Mod1Mask | Mod4Mask)

/* one combination, "Ctrl+Alt+T": its key (the unshifted one: t, not T) and modifiers; 0 if it
 * isn't one (an unknown name, only modifiers) */
static inline int slynx_key_parse(const char *s, KeySym *ks, unsigned *mods)
{
    char buf[512], *p = buf, *tok;
    while (*s == ' ')
        s++;
    snprintf(buf, sizeof buf, "%s", s);
    for (size_t n = strlen(buf); n && buf[n - 1] == ' '; n--)
        buf[n - 1] = 0;
    *ks = NoSymbol;
    *mods = 0;
    while (p) {
        tok = p;
        char *plus = strchr(p, '+');
        if (plus == p && plus[1] == 0) {    /* "Ctrl++": the plus key */
            tok = "plus";
            p = NULL;
        } else if (plus) {
            *plus = 0;
            p = plus + 1;
        } else {
            p = NULL;
        }
        if (!strcasecmp(tok, "Ctrl") || !strcasecmp(tok, "Control"))
            *mods |= ControlMask;
        else if (!strcasecmp(tok, "Alt"))
            *mods |= Mod1Mask;
        else if (!strcasecmp(tok, "Shift"))
            *mods |= ShiftMask;
        else if (!strcasecmp(tok, "Super") || !strcasecmp(tok, "Win") || !strcasecmp(tok, "Mod4"))
            *mods |= Mod4Mask;
        else if (*ks != NoSymbol)
            return 0;                       /* two keys */
        else {
            KeySym k = XStringToKeysym(tok);
            if (k == NoSymbol) {            /* "space", "escape", "page_up": the name's own case */
                char t[32];
                if (!sx_fits(t, "%s", tok))         /* that long is no key's name */
                    return 0;
                t[0] = (char) toupper((unsigned char) t[0]);
                for (char *c = t + 1; *c; c++)
                    *c = (char) tolower((unsigned char) *c);
                k = XStringToKeysym(t);
                if (k == NoSymbol) {
                    for (char *c = t; *c; c++)
                        *c = (char) tolower((unsigned char) *c);
                    k = XStringToKeysym(t);
                }
            }
            if (k == NoSymbol)
                return 0;
            KeySym lower, upper;
            XConvertCase(k, &lower, &upper);
            *ks = lower;
        }
    }
    return *ks != NoSymbol;
}

/* a combination written the way the file wants it: "Ctrl+Alt+T" */
static inline void slynx_key_format(KeySym ks, unsigned mods, char *out, size_t n)
{
    KeySym lower, upper;
    XConvertCase(ks, &lower, &upper);
    const char *name = XKeysymToString(upper != NoSymbol ? upper : ks);
    char key[32];
    snprintf(key, sizeof key, "%s", name ? name : "?");
    if (!strcmp(key, "space"))
        snprintf(key, sizeof key, "Space");
    snprintf(out, n, "%s%s%s%s%s", mods & Mod4Mask ? "Super+" : "", mods & ControlMask ? "Ctrl+" : "",
             mods & Mod1Mask ? "Alt+" : "", mods & ShiftMask ? "Shift+" : "", key);
}

/* a key that is only a modifier (pressed alone while you choose keys: wait for the rest) */
static inline int slynx_key_is_modifier(KeySym ks)
{
    return ks == XK_Shift_L || ks == XK_Shift_R || ks == XK_Control_L || ks == XK_Control_R ||
           ks == XK_Alt_L || ks == XK_Alt_R || ks == XK_Super_L || ks == XK_Super_R || ks == XK_Meta_L ||
           ks == XK_Meta_R || ks == XK_ISO_Level3_Shift || ks == XK_Caps_Lock || ks == XK_Num_Lock ||
           ks == XK_Hyper_L || ks == XK_Hyper_R || ks == XK_Mode_switch;
}

#endif
