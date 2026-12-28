/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxedit's commands that a key can be set for: the same list for slynxedit (its menus, its keyboard) and
 * slynxsys → Programs → slynxedit → Keys. In ~/.config/slynx/edit, one line per command that isn't as usual:
 *
 *   key-save-all = Ctrl+Shift+A
 *   key-comment = Ctrl+D, Ctrl+/
 *   key-wrap = none
 *
 * Written as slynx-wm's keys are (apps/wm/keys.h), and punctuation as itself: Ctrl+/ (a comma parts them:
 * Ctrl+comma). A sign that needs Shift on the keyboard in use (/ on a German one) counts without the Shift.
 *
 * What stays the text's or slynx's own can't be taken (edit_key_fixed): copy, paste, undo, the arrows, F11,
 * Ctrl+Shift+U; nor a letter alone, which is for typing. */
#ifndef SLYNX_EDIT_KEYS_H
#define SLYNX_EDIT_KEYS_H

#include "../wm/keys.h"

/* the name is the menu's too; text: only while the text has the keyboard, not in the find field */
typedef struct {
    SlynxKey k;
    int text;
} EditKey;

static const EditKey EDIT_KEYS[] = {
    { { "key-new",           N_("New"),                    "Ctrl+N" }, 0 },
    { { "key-window",        N_("New window"),             "none" }, 0 },
    { { "key-open",          N_("Open a file…"),           "Ctrl+O" }, 0 },
    { { "key-save",          N_("Save"),                   "Ctrl+S" }, 0 },
    { { "key-save-as",       N_("Save as…"),               "Ctrl+Shift+S" }, 0 },
    { { "key-save-all",      N_("Save all"),               "Ctrl+Shift+A" }, 0 },
    { { "key-reload",        N_("Reload"),                 "Ctrl+R" }, 0 },
    { { "key-close",         N_("Close"),                  "Ctrl+W" }, 0 },
    { { "key-quit",          N_("Quit"),                   "Ctrl+Q" }, 0 },
    { { "key-find",          N_("Find…"),                  "Ctrl+F" }, 0 },
    { { "key-replace",       N_("Find and replace…"),      "Ctrl+H" }, 0 },
    { { "key-find-folder",   N_("Find in the folder…"),    "Ctrl+Shift+F" }, 0 },
    { { "key-goto",          N_("Go to line…"),            "Ctrl+G" }, 0 },
    { { "key-columns",       N_("Columns…"),               "Ctrl+Shift+B" }, 0 },
    { { "key-comment",       N_("Comment on or off"),      "Ctrl+/, Ctrl+#" }, 1 },
    { { "key-comment-block", N_("Block comment on or off"), "Ctrl+*, Ctrl+?" }, 1 },    /* ? is Shift+/ on a US keyboard */
    { { "key-duplicate",     N_("Duplicate lines"),        "Ctrl+D, Ctrl+." }, 1 },
    { { "key-join",          N_("Join lines"),             "Ctrl+J" }, 1 },
    { { "key-upper",         N_("Upper case"),             "Ctrl+U" }, 1 },
    { { "key-lower",         N_("Lower case"),             "Ctrl+L" }, 1 },
    { { "key-title",         N_("Capitalize"),             "Ctrl+Alt+U" }, 1 },
    { { "key-count",         N_("Count lines and words"),  "none" }, 0 },
    { { "key-indent",        N_("Indent"),                 "none" }, 1 },
    { { "key-unindent",      N_("Remove indentation"),     "none" }, 1 },
    { { "key-numbers",       N_("Line numbers"),           "none" }, 0 },
    { { "key-wrap",          N_("Wrap long lines"),        "F10" }, 0 },
    { { "key-spaces",        N_("Spaces and tabs"),        "none" }, 0 },
    { { "key-guides",        N_("Indentation lines"),      "none" }, 0 },
    { { "key-close-all",     N_("Close all blocks"),       "none" }, 0 },
    { { "key-open-all",      N_("Open all blocks"),        "none" }, 0 },
    { { "key-split",         N_("Column view"),            "Ctrl+\\" }, 0 },
    { { "key-ai",            N_("AI mode"),                "none" }, 0 },
    { { "key-chat",          N_("Chat"),                   "none" }, 0 },
    { { "key-folder",        N_("Folder"),                 "Ctrl+B" }, 0 },
    { { "key-terminal",      N_("Terminal"),               "F4" }, 0 },
    { { "key-terminal-here", N_("Terminal window"),        "Ctrl+T" }, 0 },
    { { "key-settings",      N_("Settings"),               "Ctrl+comma" }, 0 },
};
#define EDIT_N_KEYS ((int) (sizeof EDIT_KEYS / sizeof EDIT_KEYS[0]))

/* a sign that isn't a letter or a digit */
static inline int edit_key_sign(KeySym ks)
{
    return ks > 0x20 && ks < 0x7f && !isalnum((int) ks);
}

static inline int edit_key_parse(const char *s, KeySym *ks, unsigned *mods)
{
    char t[128];
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ')
        n--;
    unsigned char last = n ? (unsigned char) s[n - 1] : 0;
    if (last > 0x20 && last < 0x7f && !isalnum(last) && (n == 1 || s[n - 2] == '+')) {   /* Ctrl+/ */
        const char *name = XKeysymToString(last);
        if (!name || n - 1 + strlen(name) >= sizeof t)
            return 0;
        memcpy(t, s, n - 1);
        strcpy(t + n - 1, name);
        s = t;
    }
    if (!slynx_key_parse(s, ks, mods))
        return 0;
    if (edit_key_sign(*ks))
        *mods &= ~(unsigned) ShiftMask;
    return 1;
}

static inline void edit_key_format(KeySym ks, unsigned mods, char *out, size_t n)
{
    if (!edit_key_sign(ks) || ks == XK_comma) {
        slynx_key_format(ks, edit_key_sign(ks) ? mods & ~(unsigned) ShiftMask : mods, out, n);
        return;
    }
    snprintf(out, n, "%s%s%s%c", mods & Mod4Mask ? "Super+" : "", mods & ControlMask ? "Ctrl+" : "",
             mods & Mod1Mask ? "Alt+" : "", (char) ks);
}

/* 1: always the text's or slynx's; 2: for typing (no Ctrl or Alt with it, and no F key); 0: free to take */
static inline int edit_key_fixed(KeySym ks, unsigned mods)
{
    unsigned m = mods & ~(unsigned) ShiftMask;
    int shift = (mods & ShiftMask) != 0;
    if (ks == XK_Escape || ks == XK_Return || ks == XK_KP_Enter || ks == XK_Tab || ks == XK_ISO_Left_Tab ||
        ks == XK_BackSpace || ks == XK_Delete || (ks == XK_F11 && !mods) || (ks >= XK_Home && ks <= XK_End))
        return 1;
    if (m == ControlMask && !shift && strchr("acvxyz0", ks < 0x7f ? (int) ks : 1))
        return 1;
    if (m == ControlMask && (ks == XK_plus || ks == XK_minus || ks == XK_equal))
        return 1;                       /* bigger, smaller, as it was */
    if (m == ControlMask && shift && (ks == XK_u || ks == XK_z))
        return 1;
    if (!m && !(ks >= XK_F1 && ks <= XK_F35))
        return 2;
    return 0;
}

#endif
