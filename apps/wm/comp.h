/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The compositor inside slynx-wm. See comp.c for how it works. */
#ifndef SLYNX_WM_COMP_H
#define SLYNX_WM_COMP_H

#include <X11/Xlib.h>
#include <X11/extensions/Xrender.h>

/* Take over the screen. 0 when it can't (another compositor runs, or an extension is missing):
 * then the windows draw straight to the screen as before, and the reason went to stderr. */
int comp_start(Display *dpy, int screen, XRenderColor desktop);

int comp_active(void);

/* the desktop's colour changed (the theme was saved) */
void comp_set_desktop(XRenderColor desktop);
/* the desktop as a picture of the screen's size (a gradient, later a wallpaper); None: the colour.
 * The picture must stay until the next call. */
void comp_set_desktop_picture(Picture pic);

/* every X event goes through here first (the WM looks at it afterwards) */
void comp_event(XEvent *ev);

/* draw a frame if something changed and the screen is ready for one; call it before waiting */
void comp_paint(void);

/* how long the event loop may sleep, in milliseconds (-1: until the next event) */
int comp_timeout_ms(void);

/* fullscreen games straight to the screen (on by default); comp_direct: 1 while one does */
void comp_allow_direct(int allow);
/* an X error came back (the WM's error handler passes them all on): if it was about what the
 * compositor draws with, it sets itself up again before the next frame, so a broken picture ends
 * in one flicker, never in a screen that stays empty */
void comp_x_error(const XErrorEvent *e);
/* set up again and draw everything (SIGUSR1 to slynx-wm: kill -USR1 $(pgrep -x slynx-wm)) */
void comp_redraw_all(void);
int comp_direct(void);
/* round corners (the theme's radius, in pixels; 0 square) for the windows the WM names: framed ones
 * that aren't maximised or fullscreen, and slynx's menus, lists and notes (_SLYNX_ROUND); their
 * border is drawn along the curve, so a coloured one runs round the corner */
void comp_set_radius(int px);
void comp_set_round(Window id, int on, int ring);   /* ring: its border's width, drawn round them */
void comp_round_query(int (*q)(Window id, int *ring));   /* asked for each new or shown window */
void comp_set_border_color(XRenderColor c);
/* shadows under framed windows, fading windows in and out (slynxsys → Appearance → Screen) */
void comp_set_effects(int shadows, int fades);
/* slow programs (wm: slow, a list of WM_CLASS names; slow-fps, slow-fps-behind): what they draw is
 * shown at most fps_focus times a second while they have the focus, fps_behind times otherwise */
void comp_set_slow(const char *classes, int fps_focus, int fps_behind);
void comp_set_focus(Window frame);  /* the focused window's frame (None: none) */
/* programs (WM_CLASS names) that go straight to the screen whenever they're the top window,
 * windowed too (wm: direct) */
void comp_set_direct_list(const char *classes);
int comp_is_direct(Window program);     /* its class is in the direct = list (a game) */
/* the window's picture as it is now, scaled into dst at x, y, w, h (its shape kept, centred);
 * 0: there is none (not shown, nothing drawn yet) */
int comp_thumbnail(Window id, Picture dst, int x, int y, int w, int h);
int comp_fading(void);   /* the theme's border colour, for those rings */
/* the program's window inside a frame of the WM's (None: it isn't one): a new frame is shown once
 * that program has drawn, not with the frame's empty inside (black) a moment before */
void comp_client_query(Window (*q)(Window frame));

#endif
