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
 * pointers. The session applies the file at startup with "slynxsys --apply", and slynx-wm calls
 * "slynxsys --new-device" when one is plugged in later (apps/wm/devices.c). */
#include "input.h"
#include "xkb.h"
#include "slynx.h"
#include "pointer.h"
#include <stdio.h>                      /* before XKBrules.h, which needs FILE */
#include <X11/XKBlib.h>
#include <X11/extensions/XKBrules.h>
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

/* the keyboard: the first layout of the list, one line, nothing else:
 *   setxkbmap -layout NAME
 * The bar's Keyboard widget runs the same line for the others. */
void input_apply_layout(Display *dpy, const Input *in)
{
    (void) dpy;
    char first[64];
    snprintf(first, sizeof first, "%.*s", (int) strcspn(in->layout, ","), in->layout);
    if (!*first)
        return;
    sx_run((char *const[]) { "setxkbmap", "-layout", first, NULL }, NULL, NULL, SX_RUN_QUIET, NULL);
}

/* only: just these devices (n_only of them), 0: all */
static void apply_pointers(const Input *in, const int *only, int n_only)
{
    Dev d[32];
    int n = devices(d, 32);
    char v[32];
    for (int i = 0; i < n; i++) {
        int mine = !n_only;
        for (int k = 0; k < n_only; k++)
            mine |= only[k] == d[i].id;
        if (!mine)
            continue;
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

void input_apply_pointers(const Input *in)
{
    apply_pointers(in, NULL, 0);
}

/* devices plugged in while slynx runs: DELAY INTERVAL MODEL LAYOUT VARIANT OPTIONS NUMBER … (slynx-wm), a
 * keyboard's number with a k before it. The keyboard as it was in use until now, not as the file has it:
 * another layout may be picked on the bar. Mouse and touchpad from the file; without one X's own values
 * stay. Only the new ones: setxkbmap would undo xmodmap on the others */
void input_new_device(Display *dpy, int argc, char **argv)
{
    if (argc < 7)
        return;
    int delay = atoi(argv[0]), interval = atoi(argv[1]), id[16], n = 0;
    for (int i = 6; i < argc && n < 16; i++) {
        id[n++] = atoi(argv[i] + (*argv[i] == 'k'));     /* a mouse may have keys too */
        if (*argv[i] != 'k' || !*argv[3])
            continue;
        char *cmd[16] = { "setxkbmap", "-device", argv[i] + 1, "-layout", argv[3], "-variant", argv[4], "-option", "" };
        int c = 9;
        if (*argv[5])                           /* the empty one first: it clears, this one adds */
            cmd[c++] = "-option", cmd[c++] = argv[5];
        if (*argv[2])
            cmd[c++] = "-model", cmd[c++] = argv[2];
        sx_run(cmd, NULL, NULL, SX_RUN_QUIET, NULL);
    }
    Input in = { .touchpad = 1 };
    int file = input_load(&in);
    /* X's own rate: the key that woke the computer may have been faster than slynx-wm's question */
    if (delay == 660 && interval == 40 && in.repeat_delay > 0 && in.repeat_rate > 0)
        delay = in.repeat_delay, interval = 1000 / in.repeat_rate;
    if (delay > 0 && interval > 0) {
        for (int i = 6; i < argc; i++)
            if (*argv[i] == 'k')
                XkbSetAutoRepeatRate(dpy, (unsigned) atoi(argv[i] + 1), (unsigned) delay, (unsigned) interval);
        XkbSetAutoRepeatRate(dpy, XkbUseCoreKbd, (unsigned) delay, (unsigned) interval);   /* a key was pressed already */
    }
    XSync(dpy, False);
    if (file)
        apply_pointers(&in, id, n);
}

/* Num Lock and Caps Lock at login: on or off through XKB's lock, nothing for Default */
void input_apply_numlock(Display *dpy, const Input *in)
{
    if (in->numlock == 1 || in->numlock == 2) {
        unsigned mask = XkbKeysymToModifiers(dpy, XK_Num_Lock);
        if (mask)
            XkbLockModifiers(dpy, XkbUseCoreKbd, mask, in->numlock == 1 ? mask : 0);
    }
    if (in->capslock == 1 || in->capslock == 2)
        XkbLockModifiers(dpy, XkbUseCoreKbd, LockMask, in->capslock == 1 ? LockMask : 0);
    XFlush(dpy);
}

void input_apply(Display *dpy, const Input *in)
{
    input_apply_layout(dpy, in);
    input_apply_keyboard(dpy, in);
    input_apply_pointers(in);
    if (*in->pointer || in->pointer_size)       /* none chosen: the one from ~/.Xresources stays */
        input_apply_pointer(dpy, in);
}

/* at once over the desktop, in slynxsys and in programs that start from now on; the window manager and GTK
 * programs follow when it's kept (the settings' message) */
void input_apply_pointer(Display *dpy, const Input *in)
{
    char theme[80];
    int size = in->pointer_size;
    snprintf(theme, sizeof theme, "%s", in->pointer);
    sx_pointer_fill(theme, sizeof theme, &size);
    sx_pointer_use(dpy, theme, size);
    sx_pointer_tell(dpy, theme, size);
    Cursor c = XCreateFontCursor(dpy, 68);      /* XC_left_ptr */
    XDefineCursor(dpy, DefaultRootWindow(dpy), c);
    XFreeCursor(dpy, c);                        /* the server keeps it while a window has it */
    XFlush(dpy);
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
        char key[64], val[320];
        if (sscanf(line, " %63s", key) != 1 || sscanf(eq + 1, " %319s", val) != 1)
            continue;
        if (!strcmp(val, "-"))
            val[0] = 0;                 /* written for "none" */
        int on = !strcmp(val, "on") || !strcmp(val, "true") || !strcmp(val, "1");
        if (!strcmp(key, "layout")) snprintf(in->layout, sizeof in->layout, "%.319s", val);
        else if (!strcmp(key, "repeat-delay")) in->repeat_delay = atoi(val);
        else if (!strcmp(key, "repeat-rate")) in->repeat_rate = atoi(val);
        else if (!strcmp(key, "mouse-speed")) in->mouse_speed = atoi(val);
        else if (!strcmp(key, "touchpad")) in->touchpad = on;
        else if (!strcmp(key, "tap")) in->tap = on;
        else if (!strcmp(key, "natural")) in->natural = on;
        else if (!strcmp(key, "touchpad-speed")) in->touchpad_speed = atoi(val);
        else if (!strcmp(key, "numlock")) in->numlock = !strcmp(val, "on") ? 1 : !strcmp(val, "off") ? 2 : 0;
        else if (!strcmp(key, "pointer-theme")) snprintf(in->pointer, sizeof in->pointer, "%.79s", val);
        else if (!strcmp(key, "pointer-size")) in->pointer_size = atoi(val);
        else if (!strcmp(key, "capslock")) in->capslock = !strcmp(val, "on") ? 1 : !strcmp(val, "off") ? 2 : 0;
    }
    fclose(f);
    return 1;
}

int input_save(const Input *in)
{
    char p[1024], tmp[1100];
    path(p, sizeof p);
    sx_mkdirs_for(p, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynx: keyboard, mouse and touchpad (slynxsys writes this; the session applies it)\n"
               "layout         = %s\n"
               "repeat-delay   = %d\n"
               "repeat-rate    = %d\n"
               "mouse-speed    = %d\n"
               "touchpad       = %s\n"
               "tap            = %s\n"
               "natural        = %s\n"
               "touchpad-speed = %d\n"
               "numlock        = %s\n"
               "capslock       = %s\n"
               "pointer-theme  = %s\n"
               "pointer-size   = %d\n",
            in->layout, in->repeat_delay, in->repeat_rate, in->mouse_speed, in->touchpad ? "on" : "off",
            in->tap ? "on" : "off", in->natural ? "on" : "off", in->touchpad_speed,
            in->numlock == 1 ? "on" : in->numlock == 2 ? "off" : "default",
            in->capslock == 1 ? "on" : in->capslock == 2 ? "off" : "default",
            *in->pointer ? in->pointer : "-", in->pointer_size);
    return fclose(f) == 0 && rename(tmp, p) == 0;
}
