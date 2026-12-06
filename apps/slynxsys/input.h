/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#ifndef SETTINGS_INPUT_H
#define SETTINGS_INPUT_H
#include <X11/Xlib.h>

typedef struct {
    char layout[128];                   /* "my_keyboard,my_keyboard": the layouts switched between */
    char variant[128];                  /* ",game": each one's variant ("" its own) */
    char switch_key[64];                /* XKB's "grp:win_space_toggle", "" none */
    int repeat_delay, repeat_rate;      /* ms, per second */
    int mouse_speed;                    /* -100 … 100 */
    int has_touchpad, touchpad, tap, natural;
    int touchpad_speed;
} Input;

void input_read(Display *dpy, Input *in);      /* what X has now */
int input_load(Input *in);                      /* ~/.config/slynx/input over it; 0 = no file */
int input_save(const Input *in);
void input_apply(Display *dpy, const Input *in);
void input_apply_layout(Display *dpy, const Input *in);
void input_apply_keyboard(Display *dpy, const Input *in);
void input_apply_pointers(const Input *in);
int kbd_load(Display *dpy, const char *layouts, const char *variants, const char *switch_key, int index);
int kbd_switch(Display *dpy, const char *what);   /* "next" or a number; 0 done */

#endif
