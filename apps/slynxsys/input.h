/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#ifndef SETTINGS_INPUT_H
#define SETTINGS_INPUT_H
#include <X11/Xlib.h>

typedef struct {
    char layout[320];                   /* "my_keyboard,my_keyboard_game": your layouts; the bar sets each one,
                                         * login the first (setxkbmap -layout NAME) */
    int repeat_delay, repeat_rate;      /* ms, per second */
    int mouse_speed;                    /* -100 … 100 */
    int has_touchpad, touchpad, tap, natural;
    int touchpad_speed;
    int synaptics;                      /* its driver is synaptics (Slackware's), not libinput */
    int pad_known;                      /* tap, natural & touchpad_speed mean something for it: read from it, or chosen */
    int numlock;                        /* at login: 0 as it comes (Default), 1 on, 2 off */
    int capslock;                       /* the same for Caps Lock */
    char pointer[80];                   /* the pointer's theme, its folder; "" the system's */
    int pointer_size;                   /* px; 0 the system's */
} Input;

void input_read(Display *dpy, Input *in);      /* what X has now */
int input_load(Input *in);                      /* ~/.config/slynx/input over it; 0 = no file */
int input_save(const Input *in);
void input_apply(Display *dpy, const Input *in);
void input_apply_layout(Display *dpy, const Input *in);
void input_apply_keyboard(Display *dpy, const Input *in);
void input_apply_pointers(const Input *in);
void input_new_device(Display *dpy, int argc, char **argv);     /* slynxsys --new-device */
void input_apply_pointer(Display *dpy, const Input *in);   /* how it looks: theme and size (lib/pointer.h) */
void input_apply_numlock(Display *dpy, const Input *in);   /* at login only: Num Lock and Caps Lock */

#endif
