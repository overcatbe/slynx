/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Keys: slynx-wm's keys (apps/wm/keys.h has the list and the defaults), one line each:
 * the keys as text ("Ctrl+Alt+T", several with commas, "none") and Set…, which takes the next keys
 * you press. Saved in ~/.config/slynx/keys; slynx-wm takes them at once. The keys that stay as
 * they are come under them. Your own: a key and a command each (own-N-key, own-N-cmd), the ones
 * there plus two empty rows (more after Apply), up to SLYNX_MAX_OWN.
 *
 * The lines, Set… and the questions serve slynxedit's keys too (keyset.h): K is the list on the page now. */
#include "../keyset.h"
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <string.h>


/* the Alt+drag switch: saved at once (slynx-wm reads it at the next Alt+click); on is the default,
 * so only "off" is written */
static void on_alt_drag(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w))
        sx_setting_remove("wm", "alt-drag");
    else
        sx_setting_put("wm", "alt-drag", "off");
    sys_status(sx_settings_save(w->win->app, "wm") ? _("Saved: the window manager changes now.")
                                                    : _("Couldn't write ~/.config/slynx/wm."));
}

static const KeySet *K;
static SxWidget *FIELD[KEYS_MOST];
static SxWidget *OWN_KEY[SLYNX_MAX_OWN], *OWN_CMD[SLYNX_MAX_OWN];
#define N_LINES (K->n + SLYNX_MAX_OWN)
#define LINES_MOST (KEYS_MOST + SLYNX_MAX_OWN)
static SxWidget *NOTE[LINES_MOST];         /* beside each key field: what's wrong with it, in red */
static struct {
    SxCallback cb;                      /* the field's own (the form's binding), called first */
    void *data;
    int seq;                            /* when it was last changed here: the newer one asks */
} PREV[LINES_MOST];
static int SEQ;
static SysForm *FORM;
static SxWidget *REMAP;                 /* the yellow note: a layout of yours puts another key on Alt … */
static void remap_check(void);
static int recheck(void);

/* the key field a Set… is for: an action's, or your own row's (K->n + row) */
static SxWidget *key_field(int which)
{
    return which < K->n ? FIELD[which] : OWN_KEY[which - K->n];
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

/* which other action (or own row: K->n + row) has this combination too? -1 none */
static int used_by(int self, KeySym ks, unsigned mods);

/* "Open slynxcontrol": its "Super" is the tap, not a combination */
static int is_super_word(int which, const char *t)
{
    return which < K->n && !strcmp(K->at(which)->id, "control") &&
           (!strcasecmp(t, "Super") || !strcasecmp(t, "Win"));
}

/* a field's combinations, one at a time: tok trimmed; 0 at the end */
static char *next_tok(char **p)
{
    while (*p && **p) {
        char *t = *p, *c = strchr(t, ',');
        *p = c ? c + 1 : NULL;
        if (c)
            *c = 0;
        while (*t == ' ')
            t++;
        for (size_t n = strlen(t); n && t[n - 1] == ' '; n--)
            t[n - 1] = 0;
        if (*t && strcasecmp(t, "none"))
            return t;
    }
    return NULL;
}

/* a line's name, for the questions: an action's, or your own key's command */
static void line_name(int which, char *out, size_t n)
{
    if (which < K->n) {
        snprintf(out, n, "%s", _(K->at(which)->name));
        return;
    }
    SxWidget *c = OWN_CMD[which - K->n];
    const char *cmd = c ? sx_entry_get(c) : "";
    snprintf(out, n, *cmd ? _("your own key (%.40s)") : _("your own key"), cmd);
}

/* the combination taken away from a line (its other keys stay; none left: "none", or empty) */
static void take_from(int which, KeySym ks, unsigned mods)
{
    SxWidget *fw = key_field(which);
    char list[512], out[512] = "", *p = list, *t;
    snprintf(list, sizeof list, "%s", sx_entry_get(fw));
    while ((t = next_tok(&p))) {
        KeySym k;
        unsigned m;
        if (K->parse(t, &k, &m) && k == ks && m == mods)
            continue;
        if (*out)
            strncat(out, ", ", sizeof out - strlen(out) - 1);
        strncat(out, t, sizeof out - strlen(out) - 1);
    }
    sx_entry_set(fw, *out ? out : which < K->n ? "none" : "");
    sx_widget_changed(fw);
}

/* the first clash on the page: line *mine has combo ks+mods that line *theirs has too (mine: the
 * one changed last here); 1 if there is one */
static int first_clash(int *mine, int *theirs, KeySym *ks, unsigned *mods)
{
    for (int a = 0; a < N_LINES; a++) {
        SxWidget *fw = key_field(a);
        if (!fw)
            continue;
        char list[512], *p = list, *t;
        snprintf(list, sizeof list, "%s", sx_entry_get(fw));
        while ((t = next_tok(&p))) {
            KeySym k;
            unsigned m;
            if (is_super_word(a, t) || !K->parse(t, &k, &m))
                continue;
            int b = used_by(a, k, m);
            if (b < 0)
                continue;
            int newer = PREV[a].seq != PREV[b].seq ? PREV[a].seq > PREV[b].seq : a > b;
            *mine = newer ? a : b;
            *theirs = newer ? b : a;
            *ks = k, *mods = m;
            return 1;
        }
    }
    return 0;
}

static int used_by(int self, KeySym ks, unsigned mods)
{
    for (int a = 0; a < K->n + SLYNX_MAX_OWN; a++) {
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
            if (K->parse(one, &k, &m) && k == ks && m == mods)
                return a;
        }
    }
    return -1;
}

/* "taken by …: use it here instead?" Use it: the key goes to line mine, line theirs loses it.
 * from_apply: asked at Apply (the key is in mine's field already), which goes on after it */
static struct {
    int mine, theirs, from_apply;
    KeySym ks;
    unsigned mods;
} ASK;
static int lines_apply(SysForm *f, char *msg, int len);

static void take_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    char combo[64], msg[256];
    K->format(ASK.ks, ASK.mods, combo, sizeof combo);
    if (button != 1) {
        snprintf(msg, sizeof msg, ASK.from_apply ? _("Not applied: %s is set twice.") : _("Not changed."), combo);
        sys_status(msg);
        recheck();
        return;
    }
    take_from(ASK.theirs, ASK.ks, ASK.mods);
    if (!ASK.from_apply) {
        sx_entry_set(key_field(ASK.mine), combo);
        sx_widget_changed(key_field(ASK.mine));
        snprintf(msg, sizeof msg, _("%s; Apply keeps it."), combo);
        sys_status(msg);
        recheck();
        return;
    }
    if (lines_apply(FORM, msg, sizeof msg))     /* the next clash, or saved */
        form_clean(FORM);
    sys_status(msg);
}

static void ask_take(int mine, int theirs, KeySym ks, unsigned mods, int from_apply)
{
    ASK.mine = mine, ASK.theirs = theirs, ASK.ks = ks, ASK.mods = mods, ASK.from_apply = from_apply;
    char combo[64], who[128], here[128], q[400];
    K->format(ks, mods, combo, sizeof combo);
    line_name(theirs, who, sizeof who);
    line_name(mine, here, sizeof here);
    snprintf(q, sizeof q, _("%s is taken by \"%s\". Use it for \"%s\" instead?"), combo, who, here);
    const char *const B[] = { _("Cancel"), _("Use it") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(form_window(FORM)->app, form_window(FORM), _("Key taken"), q, B, 2, &o, take_answer, NULL);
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
        sx_entry_set(key_field(a), a < K->n ? "none" : "");
        sx_widget_changed(key_field(a));
        sys_status(_("No key for it now; Apply keeps that."));
        capture_end();
        return 1;
    }
    KeySym lower, upper;
    XConvertCase(ks, &lower, &upper);
    unsigned mods = state & SLYNX_KEY_MODS;
    char combo[64], msg[256];
    K->format(lower, mods, combo, sizeof combo);
    KeySym as_ks;
    unsigned as_mods;
    if (K->parse(combo, &as_ks, &as_mods))      /* as the list has it: slynxedit's signs are without the Shift */
        lower = as_ks, mods = as_mods;
    capture_end();
    int fixed = K->fixed(lower, mods);
    if (fixed) {                        /* Alt+Tab, Print …: never another's */
        snprintf(msg, sizeof msg, fixed == 2 ? _("%s alone is for typing: add Ctrl or Alt.")
                                             : _("%s is always slynx's: pick another key."), combo);
        sys_status(msg);
        return 1;
    }
    int other = used_by(a, lower, mods);
    if (other >= 0) {                   /* taken: asked first */
        ask_take(a, other, lower, mods, 0);
        return 1;
    }
    sx_entry_set(key_field(a), combo);
    sx_widget_changed(key_field(a));
    if (!mods && K->whole_desktop)
        snprintf(msg, sizeof msg, _("%s alone: no program gets that key any more. Apply keeps it."), combo);
    else
        snprintf(msg, sizeof msg, _("%s; Apply keeps it."), combo);
    sys_status(msg);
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
    if (CAP.which < K->n)
        snprintf(msg, sizeof msg, _("Press the keys for \"%s\" (Esc: leave it, Backspace: none)."),
                 _(K->at(CAP.which)->name));
    else
        snprintf(msg, sizeof msg, "%s", _("Press the keys for your command (Esc: leave it, Backspace: none)."));
    sys_status(msg);
}

/* ×: no key for it; your own row: its key and its command, both. Apply keeps it */
static void on_clear(SxWidget *b, void *data)
{
    (void) b;
    int a = (int) (long) data;
    capture_end();
    if (!key_field(a))
        return;
    sx_entry_set(key_field(a), a < K->n ? "none" : "");
    sx_widget_changed(key_field(a));
    if (a >= K->n && OWN_CMD[a - K->n]) {
        sx_entry_set(OWN_CMD[a - K->n], "");
        sx_widget_changed(OWN_CMD[a - K->n]);
        sys_status(_("Removed; Apply keeps that."));
    } else {
        sys_status(_("No key for it now; Apply keeps that."));
    }
}

static SxWidget *clear_button(SxWindow *w, int a)
{
    SxWidget *x = sx_button_new(w, "×", SX_BUTTON_NORMAL);
    sx_widget_tip(x, a < K->n ? _("No key for it") : _("Remove this key and its command"));
    sx_widget_on_change(x, on_clear, (void *) (long) a);
    return x;
}

/* every line's note: not a key, always slynx's, or taken by another line; how many lines have one */
static int recheck(void)
{
    int problems = 0;
    for (int a = 0; a < N_LINES; a++) {
        SxWidget *fw = key_field(a);
        if (!fw || !NOTE[a])
            continue;
        char list[512], *p = list, *t, note[200] = "";
        snprintf(list, sizeof list, "%s", sx_entry_get(fw));
        while (!*note && (t = next_tok(&p))) {
            KeySym k;
            unsigned m;
            char combo[64], who[128];
            if (is_super_word(a, t))
                continue;
            if (!K->parse(t, &k, &m)) {
                snprintf(note, sizeof note, _("“%.40s” isn't a key"), t);
                continue;
            }
            K->format(k, m, combo, sizeof combo);
            int b = used_by(a, k, m);
            int fixed = K->fixed(k, m);
            if (fixed) {
                snprintf(note, sizeof note, fixed == 2 ? _("%s: for typing") : _("%s: always slynx's"), combo);
            } else if (b >= 0) {
                line_name(b, who, sizeof who);
                snprintf(note, sizeof note, _("%s: also %s"), combo, who);
            }
        }
        problems += *note != 0;
        sx_label_set(NOTE[a], note);
        sx_widget_show(NOTE[a], *note != 0);
    }
    sx_window_relayout(form_window(FORM));
    return problems;
}

/* a key field changed: the form's own handling, then the notes again */
static void on_key_field(SxWidget *w, void *data)
{
    int a = (int) (long) data;
    if (PREV[a].cb)
        PREV[a].cb(w, PREV[a].data);
    PREV[a].seq = ++SEQ;
    recheck();
}

/* a key field with its note (red, beside it) and the recheck after every change */
static void watch_field(SysForm *f, int a, SxWidget *fw)
{
    PREV[a].cb = fw->on_change;
    PREV[a].data = fw->data;
    PREV[a].seq = 0;
    sx_widget_on_change(fw, on_key_field, (void *) (long) a);
    NOTE[a] = sx_label_new(form_window(f), "", SX_LABEL_SMALL);
    sx_label_color(NOTE[a], &form_window(f)->app->theme.danger);
    sx_widget_show(NOTE[a], 0);
}

/* Apply: a typo or one of slynx's fixed keys waits; a key set twice asks which one gets it (the line
 * changed last here asks for it); then saved */
static int lines_apply(SysForm *f, char *msg, int len)
{
    FORM = f;
    for (int a = 0; a < N_LINES; a++) {
        SxWidget *fw = key_field(a);
        if (!fw)
            continue;
        char list[512], *p = list, *t;
        snprintf(list, sizeof list, "%s", sx_entry_get(fw));
        while ((t = next_tok(&p))) {
            KeySym k;
            unsigned m;
            char combo[64];
            if (is_super_word(a, t))
                continue;
            if (!K->parse(t, &k, &m)) {
                snprintf(msg, (size_t) len, _("Not applied: “%.40s” isn't a key."), t);
                recheck();
                return 0;
            }
            if (K->fixed(k, m)) {
                K->format(k, m, combo, sizeof combo);
                snprintf(msg, (size_t) len, K->fixed(k, m) == 2 ? _("Not applied: %s alone is for typing.")
                         : _("Not applied: %s is always slynx's, pick another key."), combo);
                recheck();
                return 0;
            }
        }
    }
    int mine, theirs;
    KeySym ks;
    unsigned mods;
    if (first_clash(&mine, &theirs, &ks, &mods)) {
        ask_take(mine, theirs, ks, mods, 1);
        snprintf(msg, (size_t) len, "%s", _("A key is set twice: see the question."));
        return 0;
    }
    int ok = form_theme_apply(f, msg, len);
    recheck();
    return ok;
}

void keyset_load(SysForm *f, const KeySet *set)
{
    K = set;
    form_theme_load(f);
    FORM = f;
    for (int a = 0; a < N_LINES; a++)
        PREV[a].seq = 0;
    recheck();
    remap_check();
}

/* back in the window: the layouts may have changed meanwhile (Input) */
void keyset_focus(SysForm *f, const KeySet *set)
{
    K = set;
    FORM = f;
    remap_check();
}

/* ---- remapped keys: a layout that puts something else on the left Alt, Ctrl or Super (my_keyboard:
 * AltGr on the left Alt) takes those keys from every combination with them. Each active layout
 * looked at as X has it now ---- */
static KeyCode key_named(XkbDescPtr x, const char *name)
{
    if (!x->names || !x->names->keys)
        return 0;
    for (int k = x->min_key_code; k <= x->max_key_code; k++)
        if (!strncmp(x->names->keys[k].name, name, XkbKeyNameLength))
            return (KeyCode) k;
    return 0;
}

/* what the key gives in group g, unshifted (a key with fewer groups: wrapped, as X does) */
static KeySym key_sym(XkbDescPtr x, KeyCode k, int g)
{
    int n = k ? XkbKeyNumGroups(x, k) : 0;
    return n ? XkbKeySymEntry(x, k, 0, g % n) : NoSymbol;
}

static const char *sym_word(KeySym s)
{
    if (s == XK_ISO_Level3_Shift || s == XK_Mode_switch)
        return _("AltGr");
    const char *w = XKeysymToString(s);
    return w ? w : _("nothing");
}

static void remap_check(void)
{
    if (!REMAP || !K->whole_desktop)
        return;
    Display *d = form_window(FORM)->app->dpy;
    /* the active layouts' names, as slynx set them: "my_keyboard,my_keyboard_game" */
    char layouts[256] = "";
    Atom type;
    int fmt;
    unsigned long n = 0, after;
    unsigned char *p = NULL;
    if (XGetWindowProperty(d, DefaultRootWindow(d), XInternAtom(d, "_XKB_RULES_NAMES", False), 0, 1024, False,
                           AnyPropertyType, &type, &fmt, &n, &after, &p) == Success && p && fmt == 8) {
        const char *s = (const char *) p, *end = s + n;
        for (int field = 0; s < end && field < 3; field++, s += strlen(s) + 1)
            if (field == 2)
                snprintf(layouts, sizeof layouts, "%s", s);
    }
    if (p)
        XFree(p);
    XkbDescPtr x = XkbGetMap(d, XkbKeySymsMask, XkbUseCoreKbd);
    char text[1200] = "";
    if (x && XkbGetNames(d, XkbKeyNamesMask, x) == Success) {
        /* the left modifier keys the combinations are made of, and what they give as they come */
        static const struct { const char *key, *name; KeySym a, b; } MODS[] = {
            { "LALT", N_("Left Alt"), XK_Alt_L, XK_Meta_L },
            { "LCTL", N_("Left Ctrl"), XK_Control_L, XK_Control_L },
            { "LWIN", N_("Left Super"), XK_Super_L, XK_Super_L },
            { "LFSH", N_("Left Shift"), XK_Shift_L, XK_Shift_L },
        };
        char *save = NULL;
        int g = 0;
        for (char *lay = strtok_r(layouts, ",", &save); lay && g < 4; lay = strtok_r(NULL, ",", &save), g++)
            for (size_t m = 0; m < sizeof MODS / sizeof MODS[0]; m++) {
                KeySym k = key_sym(x, key_named(x, MODS[m].key), g);
                if (k == NoSymbol || k == MODS[m].a || k == MODS[m].b)
                    continue;
                size_t len = strlen(text);
                snprintf(text + len, sizeof text - len, "%s%s: %s → %s", len ? "\n" : _("Remapped keys\n"), lay,
                         _(MODS[m].name), sym_word(k));
            }
    }
    if (x)
        XkbFreeKeyboard(x, 0, True);
    sx_para_set(REMAP, text);
    sx_widget_show(REMAP, *text != 0);
    sx_window_relayout(form_window(FORM));
}

static void on_defaults(SxWidget *b, void *data)
{
    (void) b; (void) data;
    for (int a = 0; a < K->n; a++)
        if (FIELD[a] && strcmp(sx_entry_get(FIELD[a]), K->at(a)->dflt)) {
            sx_entry_set(FIELD[a], K->at(a)->dflt);
            sx_widget_changed(FIELD[a]);
        }
    sys_status(_("The usual keys again; Apply keeps them."));
}

void keyset_build(SysForm *f, const KeySet *set)
{
    SxWindow *w = form_window(f);
    capture_end();
    FORM = f;
    K = set;
    SEQ = 0;
    REMAP = NULL;
    for (int a = 0; a < LINES_MOST; a++)
        NOTE[a] = NULL;
    for (int a = 0; a < KEYS_MOST; a++)
        FIELD[a] = NULL;
    for (int o = 0; o < SLYNX_MAX_OWN; o++)
        OWN_KEY[o] = OWN_CMD[o] = NULL;
    form_text(f, N_("Ctrl+Alt+T, several with commas"));
    for (int a = 0; a < K->n; a++) {
        FIELD[a] = form_setting_text_field(f, K->prog, K->at(a)->id, N_("none"), K->at(a)->dflt);
        sx_entry_chars(FIELD[a], 18);
        SxWidget *set_it = sx_button_new(w, _("Set…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(set_it, on_set, (void *) (long) a);
        watch_field(f, a, FIELD[a]);
        SxWidget *line[] = { FIELD[a], set_it, clear_button(w, a), NOTE[a] };
        form_line(f, _(K->at(a)->name), line, 4);
    }
    SxWidget *dflt = sx_button_new(w, _("The usual keys"), SX_BUTTON_NORMAL);
    sx_widget_on_change(dflt, on_defaults, NULL);
    form_row(f, NULL, dflt);
}

int keyset_apply(SysForm *f, const KeySet *set, char *msg, int len)
{
    K = set;
    return lines_apply(f, msg, len);
}

/* ---- System → Keys: slynx-wm's ---- */
/* the keys under "Always": slynx-wm's own, never anyone else's */
static int fixed_key(KeySym ks, unsigned mods)
{
    unsigned ca = ControlMask | Mod1Mask;
    if (ks == XK_Tab && (mods == Mod1Mask || mods == (Mod1Mask | ShiftMask)))
        return 1;
    if (ks == XK_Print && !mods)
        return 1;
    if (ks == XK_s && mods == (Mod4Mask | ShiftMask))
        return 1;
    if ((mods & ~ShiftMask) == ca && (ks == XK_Left || ks == XK_Right || (ks >= XK_1 && ks <= XK_8)))
        return 1;
    return mods == ca && (ks == XK_Escape || (ks >= XK_F1 && ks <= XK_F12));
}

static const SlynxKey *wm_key(int i)
{
    return &SLYNX_KEYS[i];
}

static const KeySet WM_SET = { .prog = "keys", .n = SLYNX_N_KEYS, .at = wm_key, .parse = slynx_key_parse,
                               .format = slynx_key_format, .fixed = fixed_key, .whole_desktop = 1 };

static void keys_load(SysForm *f)
{
    keyset_load(f, &WM_SET);
}

static void keys_focus(SysForm *f)
{
    keyset_focus(f, &WM_SET);
}

static int keys_apply(SysForm *f, char *msg, int len)
{
    return keyset_apply(f, &WM_SET, msg, len);
}

static void build(SysForm *f)
{
    SxWindow *w = form_window(f);
    form_left_wide(f);                  /* the keys 2/3, what's fixed 1/3 */
    form_slynx_only(f);
    keyset_build(f, &WM_SET);

    /* your own: a key and a command each; the ones there and two empty rows */
    form_heading(f, N_("Your own"));
    form_text(f, N_("Any program or shell line"));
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
    for (int o = 0; o < rows; o++) {
        char kk[32], ck[32];
        snprintf(kk, sizeof kk, "own-%d-key", o + 1);
        snprintf(ck, sizeof ck, "own-%d-cmd", o + 1);
        OWN_KEY[o] = form_setting_text_field(f, "keys", kk, N_("keys"), "");
        sx_entry_chars(OWN_KEY[o], 14);
        SxWidget *set = sx_button_new(w, _("Set…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(set, on_set, (void *) (long) (K->n + o));
        OWN_CMD[o] = form_setting_text_field(f, "keys", ck, N_("command"), "");
        watch_field(f, K->n + o, OWN_KEY[o]);
        SxWidget *line[] = { OWN_KEY[o], set, OWN_CMD[o], clear_button(w, K->n + o), NOTE[K->n + o] };
        form_line_left(f, line, 5);
    }
    form_column(f, 1);
    REMAP = sx_para_new(w, "", SX_LABEL_NOTE);  /* only when a layout takes a key from them */
    sx_widget_show(REMAP, 0);
    form_wide(f, REMAP);
    form_heading(f, N_("Fixed keys"));
    form_pair(f, N_("Alt+Tab"), N_("the window before; held: all of them, with previews"));
    form_pair(f, N_("Alt+Shift+Tab"), N_("the other way round"));
    form_pair(f, N_("Print"), N_("a picture of the screen"));
    form_pair(f, N_("Super+Shift+S"), N_("a picture of a part"));
    form_pair(f, N_("Ctrl+Alt+← →"), N_("the workspace before, after"));
    form_pair(f, N_("Ctrl+Alt+1 … 8"), N_("that workspace"));
    form_pair(f, N_("…+Shift"), N_("the window goes along"));
    form_pair(f, N_("Ctrl+Alt+Escape"), N_("frees a mouse or keyboard someone holds"));
    form_pair(f, N_("Ctrl+Alt+F1 … F12"), N_("the text consoles (X's own)"));
    form_pair(f, N_("Media keys"), N_("volume, mute, microphone, brightness, touchpad"));
    form_pair(f, N_("Alt + left drag"), N_("move"));
    form_pair(f, N_("Alt + right drag"), N_("resize"));
    {
        /* on by default; off: slynx-wm leaves Alt+click to the programs (Blender) */
        SxWidget *t = sx_toggle_new(form_window(f), _("Alt + drag moves and resizes"),
                                    sx_setting_bool("wm", "alt-drag", 1));
        sx_widget_on_change(t, on_alt_drag, NULL);
        form_line_left(f, &t, 1);
        form_text(f, N_("Off: Alt+click goes to programs (Blender)"));
    }
    form_heading(f, N_("Move, resize by keyboard"));
    form_pair(f, N_("Mouse, arrows"), N_("move or resize"));
    form_pair(f, N_("Shift+arrows"), N_("a pixel at a time"));
    form_pair(f, N_("Click, Enter"), N_("done"));
    form_pair(f, N_("Escape"), N_("back as it was"));
}

const SysPage page_keys = {
    .area = N_("System"), .name = N_("Keys"), .id = "system/keys",
    .words = "keys keyboard shortcuts hotkeys combinations own custom command volume alt f2 run super lock terminal desktop maximise "
             "maximize tile snap half move resize fullscreen window menu log out ctrl alt delete",
    .about = "Which keys do what on the whole desktop.",
    .build = build, .load = keys_load, .apply = keys_apply, .focus = keys_focus,
};
