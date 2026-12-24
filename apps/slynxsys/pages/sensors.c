/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Sensors: every temperature and fan the kernel shows (/sys/class/hwmon, lib/sysinfo.c), by chip,
 * each with a bar (out of Hardware, "some color bar with temperatures").
 *
 *   a temperature   green up to the chip's own "high" (temp*_max), yellow up to "critical"
 *                   (temp*_crit), red above; without them 80 and 100 °C. A mark where critical is.
 *   a fan           its RPM against its own highest (fan*_max), else the highest seen here
 *   lowest – highest what this page has seen since it was opened, dimmed after the number
 *
 * Read every 2 seconds, only while this tab is on screen (form_after: the timer ends with the
 * page). Nothing runs in the background, nothing when slynxsys is closed. */
#include "../sys.h"
#include "sysinfo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EVERY_MS 2000

typedef struct {
    char key[100];                  /* chip + label: the same sensor on the next reading */
    int lo, hi;                     /* seen since the page opened */
} Seen;

static struct {
    SysForm *form;
    SxWidget *bars, *head;
    HwSensor s[HW_SENSORS];
    int n;
    Seen seen[HW_SENSORS];
    int n_seen;
} P;

/* chips by what they are (their kernel driver's name in brackets) */
static void chip_name(const char *chip, char *out, size_t n)
{
    static const struct { const char *prefix, *what; } KNOWN[] = {
        { "k10temp", N_("Processor") }, { "coretemp", N_("Processor") }, { "zenpower", N_("Processor") },
        { "amdgpu", N_("Graphics") }, { "nouveau", N_("Graphics") }, { "radeon", N_("Graphics") }, { "i915", N_("Graphics") },
        { "nvme", N_("Disk") }, { "drivetemp", N_("Disk") }, { "acpitz", N_("Board") }, { "pch_", N_("Board") },
        { "mt79", N_("Wi-Fi") }, { "iwlwifi", N_("Wi-Fi") }, { "ath", N_("Wi-Fi") }, { "BAT", N_("Battery") },
        { "acpi_fan", N_("Fans") }, { "asus", N_("Fans") }, { "thinkpad", N_("Fans") }, { "dell_smm", N_("Fans") },
    };
    for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++)
        if (!strncmp(chip, KNOWN[i].prefix, strlen(KNOWN[i].prefix))) {
            snprintf(out, n, "%s (%s)", _(KNOWN[i].what), chip);
            return;
        }
    snprintf(out, n, "%s", chip);
}

static Seen *seen_of(const HwSensor *x)
{
    char key[100];
    snprintf(key, sizeof key, "%d/%s/%s/%d", x->hw, x->chip, x->label, x->fan);
    for (int i = 0; i < P.n_seen; i++)
        if (!strcmp(P.seen[i].key, key))
            return &P.seen[i];
    if (P.n_seen >= HW_SENSORS)
        return NULL;
    Seen *s = &P.seen[P.n_seen++];
    snprintf(s->key, sizeof s->key, "%s", key);
    s->lo = s->hi = x->value;
    return s;
}

/* ---- the bars: one widget, drawn here ---- */
static int row_h(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
}

static int n_rows(void)                 /* a chip's heading row, then its sensors */
{
    int rows = 0;
    for (int i = 0; i < P.n; i++)
        rows += 1 + (i == 0 || P.s[i].hw != P.s[i - 1].hw);
    return rows;
}

static void bars_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_pt(a, 300);
    *height = (n_rows() > 0 ? n_rows() : 1) * row_h(a);
}

static void bars_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int rh = row_h(a), gap = sx_space(a, SX_TO_LABEL), y = w->y;
    int label_w = w->w * 28 / 100, value_w = sx_pt(a, 187.5), bar_x = w->x + label_w + gap;
    int bar_w = w->w - label_w - value_w - 2 * gap, bar_h = sx_pt(a, 7.5);
    if (bar_w < sx_pt(a, 45))
        bar_w = sx_pt(a, 45);
    XftColor yellow, track;
    sx_color_mix(a, &t->ok, &t->danger, 50, &yellow);
    sx_color_mix(a, &t->bg, &t->fg, 10, &track);
    if (!P.n) {
        sx_text(c, a->font, &t->dim, w->x, y + (rh - sx_font_height(a->font)) / 2, _("The kernel shows no sensors here."));
        return;
    }
    for (int i = 0; i < P.n; i++) {
        HwSensor *x = &P.s[i];
        int ty = (rh - sx_font_height(a->font)) / 2;
        if (i == 0 || x->hw != P.s[i - 1].hw) {                      /* the chip: a heading */
            char name[120];
            chip_name(x->chip, name, sizeof name);
            sx_text(c, a->font_bold, &t->fg, w->x, y + ty, name);
            y += rh;
        }
        char label[80], fit[100];
        snprintf(label, sizeof label, "%s", *x->label ? x->label : x->fan ? _("fan") : _("temperature"));
        sx_text_fit(a, a->font, label, label_w - gap, fit, sizeof fit);
        sx_text(c, a->font, &t->fg, w->x + gap, y + ty, fit);
        Seen *sn = seen_of(x);
        /* the bar: where the value is between its bottom and its top */
        int bottom, top;
        const XftColor *col;
        if (x->fan) {
            bottom = 0;
            top = x->high > 0 ? x->high : sn && sn->hi > 0 ? sn->hi : x->value > 0 ? x->value : 1;
            col = &t->accent;
        } else {
            int high = x->high > 0 ? x->high : 80, crit = x->crit > 0 ? x->crit : 100;
            if (high >= crit)
                high = crit - 5;
            bottom = 20;
            top = crit + 5;
            col = x->value < high ? &t->ok : x->value < crit ? &yellow : &t->danger;
        }
        int by = y + (rh - bar_h) / 2;
        sx_rrect(c, &track, bar_x, by, bar_w, bar_h, bar_h / 2);
        double f = top > bottom ? (double) (x->value - bottom) / (top - bottom) : 0;
        if (f < 0.02)
            f = 0.02;
        if (f > 1)
            f = 1;
        sx_rrect(c, col, bar_x, by, (int) (bar_w * f), bar_h, bar_h / 2);
        if (!x->fan) {                  /* where critical is: a thin mark */
            int crit = x->crit > 0 ? x->crit : 100;
            int mx = bar_x + (int) ((double) (crit - bottom) / (top - bottom) * bar_w);
            sx_fill(c, &t->danger, mx, by - sx_pt(a, 2.25), sx_pt(a, 1.5), bar_h + sx_pt(a, 4.5));
        }
        /* the number, its limit, what was seen */
        char v[80], range[48] = "";
        if (x->fan)
            snprintf(v, sizeof v, _("%d RPM"), x->value);
        else if (x->crit > 0)
            snprintf(v, sizeof v, _("%d °C · critical %d"), x->value, x->crit);
        else
            snprintf(v, sizeof v, "%d °C", x->value);
        if (sn && sn->lo != sn->hi)
            snprintf(range, sizeof range, "   %d–%d", sn->lo, sn->hi);
        int vx = bar_x + bar_w + gap;
        sx_text(c, a->font, &t->fg, vx, y + ty, v);
        sx_text(c, a->font_small, &t->dim, vx + sx_text_width(a, a->font, v), y + ty + sx_pt(a, 1.5), range);
        y += rh;
    }
}

static const SxClass BARS = { .name = "sensor-bars", .paint = bars_paint, .size = bars_size };

/* ---- reading ---- */
static void read_now(void)
{
    P.n = hw_sensors(P.s, HW_SENSORS);
    for (int i = 0; i < P.n; i++) {
        Seen *sn = seen_of(&P.s[i]);
        if (sn) {
            if (P.s[i].value < sn->lo)
                sn->lo = P.s[i].value;
            if (P.s[i].value > sn->hi)
                sn->hi = P.s[i].value;
        }
    }
    int hottest = -1000;
    for (int i = 0; i < P.n; i++)
        if (!P.s[i].fan && P.s[i].value > hottest)
            hottest = P.s[i].value;
    char h[160];
    if (hottest > -1000)
        snprintf(h, sizeof h, ngettext("%d sensors   ·   the warmest %d °C   ·   read every %d s while this tab is open",
                                       "%d sensors   ·   the warmest %d °C   ·   read every %d s while this tab is open",
                                       (unsigned long) P.n), P.n, hottest, EVERY_MS / 1000);
    else
        snprintf(h, sizeof h, ngettext("%d sensors", "%d sensors", (unsigned long) P.n), P.n);
    sx_label_set(P.head, h);
    sx_window_relayout(form_window(P.form));
    sx_widget_redraw(P.bars);
}

static void tick(SysForm *f)
{
    read_now();
    form_after(f, EVERY_MS, tick);
}

static void load(SysForm *f)
{
    read_now();
    form_after(f, EVERY_MS, tick);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.head = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.head);
    SxWidget *b = calloc(1, sizeof *b);
    b->cls = &BARS;
    b->visible = 1;
    sx_window_add(win, b);
    P.bars = b;
    form_wide(f, P.bars);
}

const SysPage page_sensors = {
    .area = N_("System"), .name = N_("Sensors"), .id = "system/sensors",
    .words = "sensors temperature temperatures heat hot fan fans rpm cpu gpu nvme cooling thermal",
    .about = "How warm everything is, and how fast the fans turn.",

    .build = build, .load = load,
};
