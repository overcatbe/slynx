/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Keyboard, mouse and touchpad: read what X has now, change it, keep it in ~/.config/slynx/input.
 *
 *   layout       = my_keyboard
 *   repeat-delay = 660        ms before a held key repeats
 *   repeat-rate  = 25         repeats per second
 *   mouse-speed  = 0          -100 … 100
 *   touchpad     = off
 *   tap          = on
 *   natural      = off        natural scrolling: the content follows the fingers
 *   touchpad-speed = 0
 *
 * Only X.Org's own tools and libraries: XKB for the keyboard, xinput (libinput's properties) for
 * pointers. The session applies the file at startup with "slynxsys --apply". */
#include "input.h"
#include "xkb.h"
#include "slynx.h"
#include <stdio.h>                      /* before XKBrules.h, which needs FILE */
#include <X11/XKBlib.h>
#include <X11/extensions/XKBrules.h>
#include <X11/Xatom.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the devices, from xinput ---- */
typedef struct {
    int id;
    int touchpad;           /* has a "tap to click" setting */
    int accel;              /* has a speed setting */
} Dev;

static int devices(Dev *out, int max)
{
    char *list[] = { "xinput", "list", "--short", NULL }, *said = NULL;
    if (sx_run(list, NULL, NULL, SX_RUN_QUIET, &said) != 0) {
        sx_run_free(said);
        return 0;
    }
    char line[512];
    int n = 0;
    for (const char *pos = said; n < max && sx_next_line(&pos, line, sizeof line);) {
        /* pointers, and switched-off ("floating") devices, which may be the touchpad */
        if (!strstr(line, "slave  pointer") && !strstr(line, "floating slave"))
            continue;
        char *id = strstr(line, "id=");
        if (!id || strstr(line, "XTEST"))
            continue;
        /* a touchpad by its name too: one that is switched off shows none of its other settings */
        int named = strstr(line, "ouchpad") || strstr(line, "rackpad");
        out[n++] = (Dev) { atoi(id + 3), named, 0 };
    }
    sx_run_free(said);
    for (int i = 0; i < n; i++) {
        char num[16], prop[512], *props = NULL;
        snprintf(num, sizeof num, "%d", out[i].id);
        char *argv[] = { "xinput", "list-props", num, NULL };
        sx_run(argv, NULL, NULL, SX_RUN_QUIET, &props);
        for (const char *pos = props; sx_next_line(&pos, prop, sizeof prop);) {
            if (strstr(prop, "libinput Tapping Enabled ("))
                out[i].touchpad = 1;
            if (strstr(prop, "libinput Accel Speed ("))
                out[i].accel = 1;
        }
        sx_run_free(props);
    }
    return n;
}

/* a property's first value, e.g. "libinput Accel Speed (339):	0.250000" -> 0.25 */
static int prop_value(int id, const char *name, double *v)
{
    char num[16], line[512], *said = NULL;
    snprintf(num, sizeof num, "%d", id);
    char *argv[] = { "xinput", "list-props", num, NULL };
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said);
    int found = 0;
    size_t nl = strlen(name);
    for (const char *pos = said; !found && sx_next_line(&pos, line, sizeof line);) {
        char *s = line;
        while (isspace((unsigned char) *s))
            s++;
        if (!strncmp(s, name, nl) && s[nl] == ' ' && s[nl + 1] == '(') {
            char *colon = strchr(s, ':');
            if (colon) {
                *v = atof(colon + 1);
                found = 1;
            }
        }
    }
    sx_run_free(said);
    return found;
}

static void set_prop(int id, const char *name, const char *value)
{
    char num[16];
    snprintf(num, sizeof num, "%d", id);
    char *argv[] = { "xinput", "set-prop", num, (char *) name, (char *) value, NULL };
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
}

/* ---- now ---- */
void input_read(Display *dpy, Input *in)
{
    memset(in, 0, sizeof *in);
    snprintf(in->layout, sizeof in->layout, "us");
    XkbRF_VarDefsRec vd;
    char *rules = NULL;
    if (XkbRF_GetNamesProp(dpy, &rules, &vd)) {
        if (vd.layout)
            snprintf(in->layout, sizeof in->layout, "%s", vd.layout);
        if (vd.variant)
            snprintf(in->variant, sizeof in->variant, "%s", vd.variant);
        if (vd.options) {               /* the switch key: its grp: option */
            char o[256];
            snprintf(o, sizeof o, "%s", vd.options);
            for (char *s = strtok(o, ","); s; s = strtok(NULL, ","))
                if (!strncmp(s, "grp:", 4))
                    snprintf(in->switch_key, sizeof in->switch_key, "%s", s);
        }
        XFree(rules);
        XFree(vd.model), XFree(vd.layout), XFree(vd.variant), XFree(vd.options);
    }
    unsigned delay = 660, interval = 40;
    XkbGetAutoRepeatRate(dpy, XkbUseCoreKbd, &delay, &interval);
    in->repeat_delay = (int) delay;
    in->repeat_rate = interval ? (int) (1000 / interval) : 25;
    in->touchpad = 1;
    Dev d[32];
    int n = devices(d, 32);
    for (int i = 0; i < n; i++) {
        double v;
        if (d[i].touchpad) {
            in->has_touchpad = 1;
            if (prop_value(d[i].id, "Device Enabled", &v))
                in->touchpad = v != 0;
            if (prop_value(d[i].id, "libinput Tapping Enabled", &v))
                in->tap = v != 0;
            if (prop_value(d[i].id, "libinput Natural Scrolling Enabled", &v))
                in->natural = v != 0;
            if (prop_value(d[i].id, "libinput Accel Speed", &v))
                in->touchpad_speed = (int) (v * 100);
        } else if (d[i].accel && prop_value(d[i].id, "libinput Accel Speed", &v)) {
            in->mouse_speed = (int) (v * 100);
        }
    }
}

/* ---- set ---- */
void input_apply_keyboard(Display *dpy, const Input *in)
{
    if (in->repeat_rate > 0)
        XkbSetAutoRepeatRate(dpy, XkbUseCoreKbd, (unsigned) in->repeat_delay, (unsigned) (1000 / in->repeat_rate));
    XFlush(dpy);
}

static int safe(const char *s)          /* letters, digits, _ , - : and commas: it goes into a command line */
{
    for (const char *p = s; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr("_,-:", *p))
            return 0;
    return 1;
}

/* setxkbmap writes the keymap, xkbcomp gives it to X: both look into ~/.config/xkb too, so your
 * own layouts work without root */
void input_apply_layout(Display *dpy, const Input *in)
{
    if (!*in->layout || !safe(in->layout) || !safe(in->variant) || !safe(in->switch_key))
        return;
    /* X builds one keymap of all of them (each a group): one that is gone (a file deleted) would
     * take the others down with it. Left out, the rest still work */
    char lay[sizeof in->layout] = "", var[sizeof in->variant] = "", l[sizeof in->layout], v[sizeof in->variant];
    snprintf(l, sizeof l, "%s", in->layout);
    snprintf(v, sizeof v, "%s", in->variant);
    size_t a = 0, b = 0;
    int kept = 0, any_var = 0;
    for (char *lp = l, *vp = v; lp;) {
        char *lc = strchr(lp, ','), *vc = vp ? strchr(vp, ',') : NULL;
        if (lc)
            *lc = 0;
        if (vc)
            *vc = 0;
        if (*lp && xkb_exists(lp)) {
            a += (size_t) snprintf(lay + a, sizeof lay - a, "%s%s", kept ? "," : "", lp);
            b += (size_t) snprintf(var + b, sizeof var - b, "%s%s", kept ? "," : "", vp ? vp : "");
            any_var |= vp && *vp;
            kept++;
        }
        lp = lc ? lc + 1 : NULL;
        vp = vc ? vc + 1 : NULL;
    }
    if (!kept)
        return;
    if (!any_var)
        var[0] = 0;
    kbd_load(dpy, lay, var, kept > 1 ? in->switch_key : "", 0);
}

/* ---- one layout at a time ----
 * X would merge every layout of the list into one keymap (each a "group"), and a key's modifier
 * (Left Alt: AltGr? Alt?) exists only once for all of them: one layout's file can break another.
 * So the keymap holds only the layout in use, twice (two groups, the same one: nothing to clash),
 * with the switch key (grp:…) in it: XKB itself sees the key, even while a game grabs the keyboard.
 * The switch moves to the second copy; slynx-wm sees that and runs "slynxsys --keyboard next",
 * which loads the next layout the same way. _SLYNX_KBD_ACTIVE on the root: which one is in use. */
static void nth(const char *list, int i, char *out, size_t n)
{
    const char *p = list;
    for (int k = 0; k < i && p; k++) {
        p = strchr(p, ',');
        p = p ? p + 1 : NULL;
    }
    snprintf(out, n, "%.*s", p ? (int) strcspn(p, ",") : 0, p ? p : "");
}

static int count(const char *list)
{
    if (!*list)
        return 0;
    int n = 1;
    for (const char *p = list; *p; p++)
        n += *p == ',';
    return n;
}

int kbd_load(Display *dpy, const char *layouts, const char *variants, const char *switch_key, int index)
{
    int n = count(layouts);
    if (!n || !safe(layouts) || !safe(variants) || !safe(switch_key))
        return 0;
    if (index < 0 || index >= n)
        index = 0;
    char l[64], v[64], lay[140], var[140], user[1024];
    nth(layouts, index, l, sizeof l);
    nth(variants, index, v, sizeof v);
    if (n > 1)
        snprintf(lay, sizeof lay, "%s,%s", l, l), snprintf(var, sizeof var, "%s,%s", v, v);
    else
        snprintf(lay, sizeof lay, "%s", l), snprintf(var, sizeof var, "%s", v);
    if (!*v)
        var[0] = 0;
    sx_config_path("xkb", user, sizeof user);
    for (const char *p = user; *p; p++)
        if (*p == '\'' || *p == '"')
            return 0;
    /* grab:debug always: Ctrl+Alt+Escape (slynx-wm) asks X who holds the mouse when it's stuck */
    char opt[160] = " -option grab:debug";
    if (n > 1 && *switch_key) {
        char qk[120];
        snprintf(opt, sizeof opt, " -option grab:debug -option %s", sx_sh_quote(switch_key, qk, sizeof qk));
    }
    char cmd[3200], qu[1100], ql[300], qv[300];
    sx_sh_quote(user, qu, sizeof qu), sx_sh_quote(lay, ql, sizeof ql), sx_sh_quote(var, qv, sizeof qv);
    snprintf(cmd, sizeof cmd,
             "setxkbmap -I%s -layout %s -variant %s -option ''%s -print 2>/dev/null | "
             "xkbcomp -w 0 -I%s - \"$DISPLAY\" 2>/dev/null",
             qu, ql, qv, opt, qu);
    if (system(cmd) != 0)
        return 0;                       /* X kept the keymap it had */
    /* X's names, written after the keymap (loading one resets them): your whole list, so that
     * setxkbmap -query, the bar and Input show it; the keymap itself holds only the one in use */
    XkbRF_VarDefsRec vd;
    char *rules = NULL, model[64] = "pc105";
    if (XkbRF_GetNamesProp(dpy, &rules, &vd)) {
        if (vd.model)
            snprintf(model, sizeof model, "%s", vd.model);
        XFree(vd.model), XFree(vd.layout), XFree(vd.variant), XFree(vd.options);
    }
    XkbRF_VarDefsRec set = { .model = model, .layout = (char *) layouts, .variant = (char *) variants,
                             .options = n > 1 ? (char *) switch_key : (char *) "" };
    XkbRF_SetNamesProp(dpy, rules ? rules : (char *) "evdev", &set);
    XFree(rules);
    XkbLockGroup(dpy, XkbUseCoreKbd, 0);
    long idx = index;
    XChangeProperty(dpy, DefaultRootWindow(dpy), XInternAtom(dpy, "_SLYNX_KBD_ACTIVE", False), XA_CARDINAL, 32,
                    PropModeReplace, (unsigned char *) &idx, 1);
    XSync(dpy, False);
    return 1;
}

/* "slynxsys --keyboard next" (slynx-wm, the switch key) or "--keyboard N" (the bar): the list from X's
 * names, as input_apply_layout put it there; nothing when slynx didn't set the keyboard */
int kbd_switch(Display *dpy, const char *what)
{
    Atom type;
    int fmt;
    unsigned long n = 0, after;
    unsigned char *p = NULL;
    if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), XInternAtom(dpy, "_SLYNX_KBD_ACTIVE", False), 0, 1, False,
                           XA_CARDINAL, &type, &fmt, &n, &after, &p) != Success || !p || !n) {
        if (p)
            XFree(p);
        return 1;
    }
    int now = (int) *(long *) p;
    XFree(p);
    XkbRF_VarDefsRec vd;
    char *rules = NULL;
    if (!XkbRF_GetNamesProp(dpy, &rules, &vd))
        return 1;
    char lay[128] = "", var[128] = "", sw[64] = "", o[256] = "";
    snprintf(lay, sizeof lay, "%s", vd.layout ? vd.layout : "");
    snprintf(var, sizeof var, "%s", vd.variant ? vd.variant : "");
    snprintf(o, sizeof o, "%s", vd.options ? vd.options : "");
    XFree(rules), XFree(vd.model), XFree(vd.layout), XFree(vd.variant), XFree(vd.options);
    for (char *s = strtok(o, ","); s; s = strtok(NULL, ","))
        if (!strncmp(s, "grp:", 4))
            snprintf(sw, sizeof sw, "%s", s);
    int total = count(lay);
    if (!total)
        return 1;
    int to = !strcmp(what, "next") ? (now + 1) % total : atoi(what);
    return kbd_load(dpy, lay, var, sw, to) ? 0 : 1;
}

void input_apply_pointers(const Input *in)
{
    Dev d[32];
    int n = devices(d, 32);
    char v[32];
    for (int i = 0; i < n; i++) {
        if (d[i].touchpad) {
            set_prop(d[i].id, "Device Enabled", in->touchpad ? "1" : "0");
            set_prop(d[i].id, "libinput Tapping Enabled", in->tap ? "1" : "0");
            set_prop(d[i].id, "libinput Natural Scrolling Enabled", in->natural ? "1" : "0");
            snprintf(v, sizeof v, "%.2f", in->touchpad_speed / 100.0);
            set_prop(d[i].id, "libinput Accel Speed", v);
        } else if (d[i].accel) {
            snprintf(v, sizeof v, "%.2f", in->mouse_speed / 100.0);
            set_prop(d[i].id, "libinput Accel Speed", v);
        }
    }
}

void input_apply(Display *dpy, const Input *in)
{
    input_apply_layout(dpy, in);
    input_apply_keyboard(dpy, in);
    input_apply_pointers(in);
}

/* ---- the file ---- */
static void path(char *out, size_t n)
{
    sx_config_path("slynx/input", out, n);
}

int input_load(Input *in)
{
    char p[1024];
    path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq)
            continue;
        *eq = 0;
        char key[64], val[160];
        if (sscanf(line, " %63s", key) != 1 || sscanf(eq + 1, " %159s", val) != 1)
            continue;
        if (!strcmp(val, "-"))
            val[0] = 0;                 /* written for "none" */
        int on = !strcmp(val, "on") || !strcmp(val, "true") || !strcmp(val, "1");
        if (!strcmp(key, "layout")) snprintf(in->layout, sizeof in->layout, "%.127s", val);
        else if (!strcmp(key, "variant")) snprintf(in->variant, sizeof in->variant, "%.127s", val);
        else if (!strcmp(key, "switch")) snprintf(in->switch_key, sizeof in->switch_key, "%.63s", val);
        else if (!strcmp(key, "repeat-delay")) in->repeat_delay = atoi(val);
        else if (!strcmp(key, "repeat-rate")) in->repeat_rate = atoi(val);
        else if (!strcmp(key, "mouse-speed")) in->mouse_speed = atoi(val);
        else if (!strcmp(key, "touchpad")) in->touchpad = on;
        else if (!strcmp(key, "tap")) in->tap = on;
        else if (!strcmp(key, "natural")) in->natural = on;
        else if (!strcmp(key, "touchpad-speed")) in->touchpad_speed = atoi(val);
    }
    fclose(f);
    return 1;
}

int input_save(const Input *in)
{
    char p[1024], tmp[1100];
    path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynx: keyboard, mouse and touchpad (slynxsys writes this; the session applies it)\n"
               "layout         = %s\n"
               "variant        = %s\n"
               "switch         = %s\n"
               "repeat-delay   = %d\n"
               "repeat-rate    = %d\n"
               "mouse-speed    = %d\n"
               "touchpad       = %s\n"
               "tap            = %s\n"
               "natural        = %s\n"
               "touchpad-speed = %d\n",
            in->layout, *in->variant ? in->variant : "-", *in->switch_key ? in->switch_key : "-", in->repeat_delay, in->repeat_rate, in->mouse_speed, in->touchpad ? "on" : "off",
            in->tap ? "on" : "off", in->natural ? "on" : "off", in->touchpad_speed);
    return fclose(f) == 0 && rename(tmp, p) == 0;
}
