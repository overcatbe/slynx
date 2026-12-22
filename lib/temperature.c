/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The screens' colour temperature, set by hand: 6500 K is neutral (the screen's own colours), less is
 * warmer: less green, much less blue. The graphics card does it (XRandR's gamma table, one for each screen
 * that's on), so nothing is drawn differently, slower, or warmer in a screenshot.
 *
 * ~/.config/slynx/temperature:
 *   kelvin = 4500      now
 *   warm = 4500        the last warm one: the middle click on slynxbar's widget goes back to it
 *
 * Set by slynxbar's widget and slynxsys → Appearance → Screen; slynx-wm sets it at login and when the screens
 * change. Never touched (no kelvin line): the tables are left alone, somebody else's calibration stays. */
#include "slynx.h"
#include <X11/extensions/Xrandr.h>
#include <math.h>
#include <stdio.h>

#define SAVE_MS 400                 /* saved once the slider rests, not at every step */
static int SAVE;                    /* the timer; 0: nothing to save */

int sx_temperature(void)
{
    return sx_setting_int("temperature", "kelvin", SX_KELVIN_NEUTRAL, SX_KELVIN_WARMEST, SX_KELVIN_NEUTRAL);
}

int sx_temperature_warm(void)
{
    return sx_setting_int("temperature", "warm", 4500, SX_KELVIN_WARMEST, SX_KELVIN_NEUTRAL - SX_KELVIN_STEP);
}

/* a black body's green and blue at k, 0 … 1 (Tanner Helland's fit; red stays full below 6600 K) */
static double green(double k)
{
    return (99.4708025861 * log(k / 100) - 161.1195681661) / 255;
}

static double blue(double k)
{
    return (138.5177312231 * log(k / 100 - 10) - 305.0447927307) / 255;
}

void sx_temperature_show(Display *d, int kelvin)
{
    double g = green(kelvin) / green(SX_KELVIN_NEUTRAL), b = blue(kelvin) / blue(SX_KELVIN_NEUTRAL);
    int ev, err;
    if (!XRRQueryExtension(d, &ev, &err))
        return;
    XRRScreenResources *r = XRRGetScreenResourcesCurrent(d, DefaultRootWindow(d));
    if (!r)
        return;
    for (int i = 0; i < r->ncrtc; i++) {
        XRRCrtcInfo *c = XRRGetCrtcInfo(d, r, r->crtcs[i]);
        int on = c && c->mode, n = on ? XRRGetCrtcGammaSize(d, r->crtcs[i]) : 0;
        if (c)
            XRRFreeCrtcInfo(c);
        XRRCrtcGamma *t = n > 1 ? XRRAllocGamma(n) : NULL;
        if (!t)
            continue;
        for (int k = 0; k < n; k++) {
            double v = 65535.0 * k / (n - 1);
            t->red[k] = (unsigned short) (v + 0.5);
            t->green[k] = (unsigned short) (v * g + 0.5);
            t->blue[k] = (unsigned short) (v * b + 0.5);
        }
        XRRSetCrtcGamma(d, r->crtcs[i], t);
        XRRFreeGamma(t);
    }
    XRRFreeScreenResources(r);
    XFlush(d);
}

static void save(SxApp *app, void *data)
{
    (void) data;
    SAVE = 0;
    sx_settings_save(app, "temperature");
}

void sx_temperature_set(SxApp *app, int kelvin)
{
    int k = kelvin < SX_KELVIN_WARMEST ? SX_KELVIN_WARMEST : kelvin > SX_KELVIN_NEUTRAL ? SX_KELVIN_NEUTRAL : kelvin;
    char v[16];
    if (k == sx_temperature())
        return;
    snprintf(v, sizeof v, "%d", k);
    sx_setting_put("temperature", "kelvin", v);
    if (k < SX_KELVIN_NEUTRAL)
        sx_setting_put("temperature", "warm", v);
    sx_temperature_show(app->dpy, k);
    if (SAVE)
        sx_after_cancel(app, SAVE);
    SAVE = sx_after(app, SAVE_MS, save, NULL);
}

void sx_temperature_toggle(SxApp *app)
{
    sx_temperature_set(app, sx_temperature() < SX_KELVIN_NEUTRAL ? SX_KELVIN_NEUTRAL : sx_temperature_warm());
}

/* the program ends (sx_close): what isn't saved yet, now */
void temperature_end(SxApp *app)
{
    if (SAVE) {
        sx_after_cancel(app, SAVE);
        save(app, NULL);
    }
}
