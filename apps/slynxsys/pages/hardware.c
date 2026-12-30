/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Hardware: what the machine is made of and how it's doing, live (every two seconds),
 * without root and without inxi: the machine and system, the processor, memory, graphics (with who
 * holds its memory), disks and what's mounted, and every sensor (lib/sysinfo.c, ../gpu.c). */
#include "../sys.h"
#include "gpu.h"
#include "sysinfo.h"
#include <stdio.h>
#include <string.h>

#define GPU_SHOWN 2
enum { G_GPU = 1 };                 /* G_GPU + i: card i */

static struct {
    SysForm *form;
    SxWidget *machine, *board, *system, *uptime;
    SxWidget *cpu, *cores, *speed, *load, *ctemp;
    SxWidget *mem, *avail, *swap;
    SxWidget *g_name[GPU_SHOWN], *g_vram[GPU_SHOWN], *g_gtt[GPU_SHOWN], *g_busy[GPU_SHOWN];
    SxWidget *users, *disks, *mounts, *sensors;
    char u_text[GPU_USERS][120], d_text[HW_DISKS][200], m_text[HW_MOUNTS][1500], s_text[HW_SENSORS][120];
    const char *u_rows[GPU_USERS], *d_rows[HW_DISKS], *m_rows[HW_MOUNTS], *s_rows[HW_SENSORS];
} P;

static void gb(char *out, size_t n, long long bytes)
{
    double g = bytes / 1073741824.0;
    if (g >= 1000)
        snprintf(out, n, "%.1f TB", g / 1024);
    else if (g >= 10)
        snprintf(out, n, "%.0f GB", g);
    else if (g >= 1)
        snprintf(out, n, "%.1f GB", g);
    else
        snprintf(out, n, "%.0f MB", bytes / 1048576.0);
}

static void of(char *out, size_t n, long long used, long long total)
{
    char a[32], b[32];
    gb(a, sizeof a, used);
    gb(b, sizeof b, total);
    snprintf(out, n, _("%s of %s   (%lld%%)"), a, b, total ? used * 100 / total : 0);
}

/* the processor's own temperature: k10temp's or zenpower's Tctl (AMD; zenpower, the out-of-tree
 * driver some Ryzen owners use instead: SCerovec, LQ), else its Tdie; coretemp's Package (Intel);
 * an ARM chip's: the warmest of its core and package zones (bigcore0_thermal, cpu_thermal …) */
static int cpu_temp(const HwSensor *s, int n)
{
    static const char *const ZONES[] = { "cpu", "bigcore", "littlecore", "package" };
    int tdie = -1, zone = -1;
    for (int i = 0; i < n; i++) {
        size_t len = strlen(s[i].chip);
        if (!s[i].fan && len > 8 && !strcmp(s[i].chip + len - 8, "_thermal"))
            for (size_t k = 0; k < sizeof ZONES / sizeof ZONES[0]; k++)
                if (!strncmp(s[i].chip, ZONES[k], strlen(ZONES[k])) && s[i].value > zone)
                    zone = s[i].value;
        if (s[i].fan || (strcmp(s[i].chip, "k10temp") && strcmp(s[i].chip, "coretemp") && strcmp(s[i].chip, "zenpower")))
            continue;
        if (!strcmp(s[i].label, "Tctl") || !strncmp(s[i].label, "Package", 7) || !*s[i].label)
            return s[i].value;
        if (!strcmp(s[i].label, "Tdie") && tdie < 0)
            tdie = s[i].value;
    }
    return tdie >= 0 ? tdie : zone;
}

static void fill(void)
{
    HwInfo h;
    hw_read(&h);
    char t[400], a[64];
    snprintf(t, sizeof t, "%s %s", h.vendor, h.product);
    sx_label_set(P.machine, t);
    snprintf(t, sizeof t, _("%s   ·   BIOS %s from %s"), h.board, h.bios, h.bios_date);
    sx_label_set(P.board, t);
    snprintf(t, sizeof t, _("%s   ·   kernel %s"), h.os, h.kernel);
    sx_label_set(P.system, t);
    long d = h.uptime / 86400, hr = h.uptime % 86400 / 3600, mi = h.uptime % 3600 / 60;
    if (d)
        snprintf(t, sizeof t, ngettext("%ld day, %ld h %ld min", "%ld days, %ld h %ld min", (unsigned long) d), d, hr, mi);
    else
        snprintf(t, sizeof t, _("%ld h %ld min"), hr, mi);
    sx_label_set(P.uptime, t);
    sx_label_set(P.cpu, h.cpu);
    snprintf(t, sizeof t, _("%d cores, %d threads"), h.cores, h.threads);
    sx_label_set(P.cores, t);
    if (h.mhz_max)
        snprintf(t, sizeof t, _("%d MHz now   ·   up to %d MHz"), h.mhz_now, h.mhz_max);
    else
        snprintf(t, sizeof t, _("%d MHz"), h.mhz_now);
    sx_label_set(P.speed, t);
    if (h.load >= 0)
        snprintf(t, sizeof t, "%d%%", h.load);
    else
        snprintf(t, sizeof t, "…");
    sx_label_set(P.load, t);
    static HwSensor s[HW_SENSORS];
    int ns = hw_sensors(s, HW_SENSORS), ct = cpu_temp(s, ns);
    snprintf(t, sizeof t, ct >= 0 ? _("%d °C") : _("not told"), ct);
    sx_label_set(P.ctemp, t);
    of(t, sizeof t, h.mem_total - h.mem_avail, h.mem_total);
    sx_label_set(P.mem, t);
    gb(a, sizeof a, h.mem_avail);
    snprintf(t, sizeof t, _("%s free for programs"), a);
    sx_label_set(P.avail, t);
    if (h.swap_total)
        of(t, sizeof t, h.swap_total - h.swap_free, h.swap_total);
    else
        snprintf(t, sizeof t, "%s", _("none"));
    sx_label_set(P.swap, t);
    /* graphics */
    Gpu g[GPU_MAX];
    int ng = gpu_read(g, GPU_MAX);
    for (int i = 0; i < GPU_SHOWN; i++) {
        form_show_group(P.form, G_GPU + i, i < ng);
        if (i >= ng)
            continue;
        snprintf(t, sizeof t, "%.*s   (%.60s)", (int) sizeof t - 70, g[i].name, g[i].vendor);   /* shown */
        sx_label_set(P.g_name[i], t);
        if (g[i].vram_total)
            of(t, sizeof t, g[i].vram_used, g[i].vram_total);
        else if (!g[i].shared && (!strcmp(g[i].vendor, "NVIDIA") || !strcmp(g[i].vendor, "Intel")))
            snprintf(t, sizeof t, "%s", _("not told"));     /* a card with its own, it doesn't say how much */
        else
            snprintf(t, sizeof t, "%s", _("the system's memory"));
        sx_label_set(P.g_vram[i], t);
        if (g[i].gtt_total)
            of(t, sizeof t, g[i].gtt_used, g[i].gtt_total);
        else
            snprintf(t, sizeof t, "%s", _("none"));
        sx_label_set(P.g_gtt[i], t);
        char b1[32], b2[32];
        snprintf(b1, sizeof b1, "%s", _("not told"));
        snprintf(b2, sizeof b2, "%s", _("not told"));
        if (g[i].busy >= 0)
            snprintf(b1, sizeof b1, "%d%%", g[i].busy);
        if (g[i].temp >= 0)
            snprintf(b2, sizeof b2, _("%d °C"), g[i].temp);
        snprintf(t, sizeof t, _("busy %s   ·   %s"), b1, b2);
        sx_label_set(P.g_busy[i], t);
    }
    GpuUser u[GPU_USERS];
    int nu = gpu_users(u, GPU_USERS);
    for (int i = 0; i < nu; i++) {
        char v[32], w[32];
        gb(v, sizeof v, u[i].vram);
        gb(w, sizeof w, u[i].gtt);
        /* TRANSLATORS: a list row (graphics memory of one program); the tabs separate its columns, keep them */
        snprintf(P.u_text[i], sizeof P.u_text[0], _("%s\town %s\tshared %s"), u[i].comm, v, w);
        P.u_rows[i] = P.u_text[i];
    }
    sx_list_set_items(P.users, P.u_rows, nu, -1);
    /* disks */
    HwDisk dk[HW_DISKS];
    int nd = hw_disks(dk, HW_DISKS);
    for (int i = 0; i < nd; i++) {
        gb(a, sizeof a, dk[i].size);
        snprintf(P.d_text[i], sizeof P.d_text[0], "%.40s\t%.20s\t%.100s\t%s", dk[i].name, a, dk[i].model,
                 dk[i].ssd ? "SSD" : "");
        P.d_rows[i] = P.d_text[i];
    }
    sx_list_set_items(P.disks, P.d_rows, nd, -1);
    HwMount mt[HW_MOUNTS];
    int nm = hw_mounts(mt, HW_MOUNTS);
    for (int i = 0; i < nm; i++) {
        char fr[32], sz[32];
        gb(fr, sizeof fr, mt[i].free);
        gb(sz, sizeof sz, mt[i].size);
        /* TRANSLATORS: a list row (a mounted disk); the tabs separate its columns, keep them */
        snprintf(P.m_text[i], sizeof P.m_text[0], _("%s\t%s free\tof %s\t%s\t%s"), mt[i].dir, fr, sz,
                 strncmp(mt[i].dev, "/dev/", 5) ? mt[i].dev : mt[i].dev + 5, mt[i].type);
        P.m_rows[i] = P.m_text[i];
    }
    sx_list_set_items(P.mounts, P.m_rows, nm, -1);
}

static void tick(SysForm *f)
{
    fill();
    form_after(f, 2000, tick);
}

static void load(SysForm *f)
{
    fill();
    form_after(f, 2000, tick);
}

/* a list as tall as its rows (they don't change often: disks, sensors) */
static SxWidget *list_for(SysForm *f, SxWindow *win, int rows)
{
    SxApp *a = win->app;
    SxWidget *l = sx_list_new(win, NULL, 0, -1);
    int rh = sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
    if (rows < 1)
        rows = 1;
    form_tall(f, l, sx_to_pt(a, rows * rh) + 3);
    return l;
}

static SxWidget *row(SysForm *f, SxWindow *win, const char *label)
{
    SxWidget *v = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, label, v);
    return v;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    form_full_width(f);
    form_heading(f, N_("This machine"));
    P.machine = row(f, win, N_("Machine"));
    /* TRANSLATORS: the mainboard */
    P.board = row(f, win, N_("Board"));
    P.system = row(f, win, N_("System"));
    P.uptime = row(f, win, N_("Running for"));
    form_heading(f, N_("Processor"));
    P.cpu = row(f, win, N_("Model"));
    P.cores = row(f, win, N_("Cores"));
    P.speed = row(f, win, N_("Speed"));
    /* TRANSLATORS: how busy the processor is */
    P.load = row(f, win, N_("Load"));
    P.ctemp = row(f, win, N_("Temperature"));
    form_heading(f, N_("Memory"));
    P.mem = row(f, win, N_("In use"));
    P.avail = row(f, win, N_("Available"));
    P.swap = row(f, win, N_("Swap"));
    form_heading(f, N_("Graphics"));
    for (int i = 0; i < GPU_SHOWN; i++) {
        form_group(f, G_GPU + i);
        /* TRANSLATORS: the graphics card */
        P.g_name[i] = row(f, win, N_("Card"));
        P.g_vram[i] = row(f, win, N_("Own memory"));
        P.g_gtt[i] = row(f, win, N_("Shared memory"));
        /* TRANSLATORS: the graphics card right now: how busy, how warm */
        P.g_busy[i] = row(f, win, N_("Now"));
    }
    form_group(f, 0);
    /* how many rows the lists get: what's there now */
    GpuUser u[GPU_USERS];
    HwDisk dk[HW_DISKS];
    HwMount mt[HW_MOUNTS];
    int nu = gpu_users(u, GPU_USERS), nd = hw_disks(dk, HW_DISKS), nm = hw_mounts(mt, HW_MOUNTS);
    form_column(f, 1);                  /* the right column, as in Appearance */
    form_heading(f, N_("Who holds graphics memory"));
    P.users = list_for(f, win, nu + 2);
    form_heading(f, N_("Disks"));
    P.disks = list_for(f, win, nd);
    P.mounts = list_for(f, win, nm);    /* the sensors: their own tab now (sensors.c) */
    form_column(f, 0);
}

const SysPage page_hardware = {
    .area = N_("System"), .name = N_("Hardware"), .id = "system/hardware",
    .words = "hardware cpu processor ram memory gpu graphics vram gtt disk drive ssd nvme sensors temperature "
             "fan bios board inxi uptime swap",
    .about = "What the machine is made of, and how it's doing.",

    .build = build, .load = load,
};
