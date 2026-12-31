/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → power: the battery, the screen's brightness, and what happens when you leave the
 * computer alone (dim, screen off, lock, sleep: plugged in and on battery each their own), when
 * the lid closes, when the power button is pressed, when the battery runs low.
 *
 * The battery is read every few seconds; the brightness changes at once. The rest is saved with
 * Apply into ~/.config/slynx/power (../../power/powerconf.c), and slynx-power, which does it all,
 * reads it again by itself. */
#include "../sys.h"
#include "power.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { G_BAT = 1, G_NOBAT, G_RATE, G_LIGHT, G_ACPID, G_LID, G_HEALTH, G_DIM_BAT };

/* minutes to choose from */
static const int MINUTES[] = { 0, 1, 2, 3, 5, 10, 15, 20, 30, 45, 60, 90, 120, 180 };
#define N_MIN ((int) (sizeof MINUTES / sizeof MINUTES[0]))
static const int DIM_TO[] = { 10, 20, 30, 50, 70 };
static const int WARN[] = { 5, 10, 15, 20, 25 };
static const int LOW[] = { 0, 2, 3, 5, 10 };
static const int LIGHT[] = { 0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
static const int LIMIT[] = { 0, 100, 90, 80, 70, 60 };

static struct {
    SysForm *form;
    PowerConf c;
    SxWidget *charge, *energy, *health, *rate, *limit, *light;
    SxWidget *saver[2], *dim[2], *off[2], *lock[2], *sleep[2], *lid[2], *saver_lock[2];
    int lid_here;                       /* a lid to close (lid_present) */
    SxWidget *dim_to, *button, *warn, *low, *lock_sleep, *limit_dd, *boot, *login_light;
    unsigned token;
    int boot_busy;
    const char *min_names[N_MIN + 1];
    char min_text[N_MIN + 1][32];
    int light_max;
} P;

static const char *minutes_text(int m, char *out, size_t n)
{
    if (!m)
        snprintf(out, n, "%s", _("never"));
    else if (m % 60 == 0)
        snprintf(out, n, ngettext("1 hour", "%d hours", (unsigned long) (m / 60)), m / 60);
    else if (m == 90)
        snprintf(out, n, "%s", _("1½ hours"));
    else
        snprintf(out, n, ngettext("1 minute", "%d minutes", (unsigned long) m), m);
    return out;
}

/* the minutes as a dropdown's names (and a value the list doesn't have, at the end) */
static int min_index(int m)
{
    for (int i = 0; i < N_MIN; i++)
        if (MINUTES[i] == m)
            return i;
    return -1;
}

static void set_minutes(SxWidget *dd, int m)
{
    int i = min_index(m), n = N_MIN;
    static char extra[32];
    if (i < 0) {                        /* written by hand in the file: shown as it is */
        P.min_names[N_MIN] = minutes_text(m, extra, sizeof extra);
        i = N_MIN;
        n = N_MIN + 1;
    }
    sx_dropdown_set_items(dd, P.min_names, n, i);
}

static int get_minutes(SxWidget *dd, int was)
{
    int i = sx_dropdown_get(dd);
    return i >= 0 && i < N_MIN ? MINUTES[i] : was;
}

static int pick(const int *vals, int n, int v)
{
    for (int i = 0; i < n; i++)
        if (vals[i] == v)
            return i;
    return 0;
}

/* ---- a laptop or a desktop: the battery (below) and the lid ----
 * A lid is /proc/acpi/button/lid/<name>, or an input device that has the lid switch (SW_LID, bit 0
 * of capabilities/sw: "Lid Switch"; HDMI and headset jacks have other bits). None: a desktop, a
 * mini PC or a VM, and nothing about closing it is shown. SLYNX_LID=0/1 says it for tests. */
static int lid_present(void)
{
    const char *t = getenv("SLYNX_LID");
    if (t && *t)
        return *t == '1';
    DIR *d = opendir("/proc/acpi/button/lid");
    if (d) {
        struct dirent *e;
        int found = 0;
        while (!found && (e = readdir(d)))
            found = e->d_name[0] != '.';
        closedir(d);
        if (found)
            return 1;
    }
    d = opendir("/sys/class/input");
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (strncmp(e->d_name, "input", 5))
            continue;
        char p[300], v[64] = "";
        snprintf(p, sizeof p, "/sys/class/input/%.200s/capabilities/sw", e->d_name);
        FILE *f = fopen(p, "r");
        if (f) {
            if (fgets(v, sizeof v, f)) {
                /* a hex mask, the last word the lowest bits */
                char *last = strrchr(v, ' ');
                found = (strtoul(last ? last + 1 : v, NULL, 16) & 1) != 0;
            }
            fclose(f);
        }
    }
    closedir(d);
    return found;
}

/* ---- the battery, every few seconds ---- */
static void show_battery(void)
{
    Battery b;
    int has = battery_read(&b);
    form_show_group(P.form, G_BAT, has);       /* a laptop: the battery, "On battery", its warnings */
    form_show_group(P.form, G_NOBAT, !has);    /* a desktop: one set of times, without a battery */
    form_show_group(P.form, G_LID, P.lid_here);
    int now, max;
    form_show_group(P.form, G_DIM_BAT, has && backlight_get(&now, &max));
    if (!has) {
        form_show_group(P.form, G_HEALTH, 0);
        form_show_group(P.form, G_RATE, 0);    /* its "Now" line is the battery's too */
        return;
    }
    char s[200];
    snprintf(s, sizeof s, "%d %%  ·  %s", b.percent,
             b.full ? _("full") : b.charging ? _("charging") : b.plugged ? _("plugged in, not charging") : _("on battery"));
    sx_label_set(P.charge, s);
    snprintf(s, sizeof s, _("%.1f of %.1f Wh"), b.now_wh, b.full_wh);
    sx_label_set(P.energy, s);
    form_show_group(P.form, G_HEALTH, b.design_wh > 0);
    if (b.design_wh > 0) {
        snprintf(s, sizeof s, _("%d %% (of %.0f Wh new)"), (int) (100 * b.full_wh / b.design_wh + 0.5), b.design_wh);
        sx_label_set(P.health, s);
    }
    int rate = b.watts > 0.1 && !b.full;
    form_show_group(P.form, G_RATE, rate);
    if (rate) {
        /* TRANSLATORS: the power flowing in (charging) or out of the battery: "12.3 W in" */
        int n = snprintf(s, sizeof s, "%.1f W %s", b.watts, b.charging ? _("in") : _("out"));
        if (b.minutes >= 0)
            /* TRANSLATORS: "  ·  2 h 05 min to full" or "… left" */
            snprintf(s + n, sizeof s - (size_t) n, _("  ·  %d h %02d min %s"), b.minutes / 60, b.minutes % 60,
                     b.charging ? _("to full") : _("left"));
        sx_label_set(P.rate, s);
    }
    if (b.limit > 0)
        snprintf(s, sizeof s, b.limit < 100 ? _("charges up to %d %%") : _("charges up to %d %% (no limit)"), b.limit);
    else
        snprintf(s, sizeof s, "%s", _("this battery has no charge limit"));
    sx_label_set(P.limit, s);
}

/* ---- the limit at boot too: at once, no Apply (slynx-roothelper charge-limit-boot, the administrator's
 * password). The number kept for the boot follows the setting by itself afterwards: slynx-power
 * sets the new limit, and slynx-roothelper keeps it for the boot too while it's on. ---- */
#define LIMIT_FILE "/etc/slynx/charge-limit"
#define LIMIT_RC "/etc/rc.d/rc.slynx-charge-limit"
#define LIMIT_UNIT "slynx-charge-limit.service"

static int by_systemd(void)
{
    return access("/run/systemd/system", F_OK) == 0;
}

/* systemd: the unit enabled; Slackware: rc.slynx-charge-limit executable. And the number kept. */
static int boot_on(void)
{
    if (access(LIMIT_FILE, F_OK))
        return 0;
    if (by_systemd())
        return access("/etc/systemd/system/multi-user.target.wants/" LIMIT_UNIT, F_OK) == 0;
    struct stat st;
    return stat(LIMIT_RC, &st) == 0 && (st.st_mode & 0111);
}

static int boot_possible(void)
{
    if (by_systemd())
        return access("/etc/systemd/system/" LIMIT_UNIT, F_OK) == 0 || access("/usr/lib/systemd/system/" LIMIT_UNIT, F_OK) == 0
               || access("/lib/systemd/system/" LIMIT_UNIT, F_OK) == 0;
    return access(LIMIT_RC, F_OK) == 0;
}

/* on: always switchable off; off: only with a limit saved to switch on */
static void boot_show(void)
{
    int on = boot_on();
    sx_check_set(P.boot, on);
    sx_widget_disable(P.boot, P.boot_busy || !boot_possible() || (!on && !P.c.charge_limit));
    sx_widget_tip(P.boot, !on && !P.c.charge_limit ? _("No limit set yet.") : NULL);
}

static void boot_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    P.boot_busy = 0;
    if (!sys_form_is(P.form, P.token))
        return;
    boot_show();
    char msg[500];
    sys_root_said(code, out, "", _("Not changed"), msg, sizeof msg);
    sys_status(code ? msg : boot_on() ? _("At boot too.") : _("Not at boot."));
}

static void boot_set(SxApp *app, int on)
{
    char n[16];
    snprintf(n, sizeof n, "%d", P.c.charge_limit);
    char *argv[] = { "pkexec", LIBEXECDIR "/slynx-roothelper", "charge-limit-boot", on ? n : "off", NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_STDERR, boot_done, NULL) > 0) {
        P.boot_busy = 1;
        sx_widget_disable(P.boot, 1);
        sys_status(_("Root password needed …"));
    } else {
        boot_show();
    }
}

static void on_boot(SxWidget *w, void *data)
{
    (void) data;
    if (P.boot_busy)
        return;
    if (sx_check_get(w) && !P.c.charge_limit) {
        boot_show();
        return;
    }
    boot_set(w->win->app, sx_check_get(w));
}

static void tick(SysForm *f)
{
    show_battery();
    form_after(f, 5000, tick);
}

/* ---- the brightness: at once, no Apply ---- */
static void on_light(SxWidget *w, void *data)
{
    (void) data;
    int pct = sx_slider_get(w);
    if (pct < 1)
        pct = 1;                        /* never all dark by the slider */
    if (!backlight_set((int) ((long) P.light_max * pct / 100)))
        sys_status(_("elogind didn't set the brightness."));
}

/* Slackware's acpid shuts down on the power key by itself (/etc/acpi/acpi_handler.sh: "power)
 * /sbin/init 0"), past elogind and us: the button can't ask, and a laptop that sends a power key
 * as it wakes shuts down after every sleep */
static int acpid_shuts_down(void)
{
    FILE *f = fopen("/etc/acpi/acpi_handler.sh", "r");
    if (!f)
        return 0;
    char line[256];
    int yes = 0;
    while (fgets(line, sizeof line, f))
        if (strstr(line, "power)") && strstr(line, "init 0") && !strchr(line, '#'))
            yes = 1;
    fclose(f);
    return yes && sx_proc_running("acpid");
}

static void on_change(SxWidget *w, void *data)
{
    (void) w; (void) data;
    form_changed(P.form);
}

/* no screensaver: none when locked by hand either */
static void saver_lock_show(void)
{
    for (int k = 0; k < 2; k++)
        sx_widget_disable(P.saver_lock[k], !get_minutes(P.saver[k], P.c.saver[k]));
}

static void on_saver(SxWidget *w, void *data)
{
    saver_lock_show();
    on_change(w, data);
}

static void load(SysForm *f)
{
    power_conf_load(&P.c);
    for (int k = 0; k < 2; k++) {
        set_minutes(P.saver[k], P.c.saver[k]);
        set_minutes(P.dim[k], P.c.dim[k]);
        set_minutes(P.off[k], P.c.off[k]);
        set_minutes(P.lock[k], P.c.lock[k]);
        set_minutes(P.sleep[k], P.c.sleep[k]);
        sx_dropdown_set(P.lid[k], P.c.lid[k]);
        sx_check_set(P.saver_lock[k], P.c.saver_lock[k]);
    }
    saver_lock_show();
    sx_dropdown_set(P.dim_to, pick(DIM_TO, 5, P.c.dim_to));
    sx_dropdown_set(P.button, P.c.button);
    sx_dropdown_set(P.warn, pick(WARN, 5, P.c.low_warn));
    sx_dropdown_set(P.low, pick(LOW, 5, P.c.low_sleep));
    sx_check_set(P.lock_sleep, P.c.lock_sleep);
    form_show_group(f, G_ACPID, acpid_shuts_down());
    sx_dropdown_set(P.login_light, pick(LIGHT, 12, P.c.login_light));
    sx_dropdown_set(P.limit_dd, pick(LIMIT, 6, P.c.charge_limit));
    boot_show();
    int now, max;
    int has = backlight_get(&now, &max);
    form_show_group(f, G_LIGHT, has);   /* no backlight (a monitor on a desktop): no dimming either */
    if (has) {
        P.light_max = max;
        sx_slider_set(P.light, (int) ((long) now * 100 / max));
    }
    show_battery();
    form_after(f, 5000, tick);
}

static int apply(SysForm *f, char *msg, int len)
{
    for (int k = 0; k < 2; k++) {
        P.c.saver[k] = get_minutes(P.saver[k], P.c.saver[k]);
        P.c.dim[k] = get_minutes(P.dim[k], P.c.dim[k]);
        P.c.off[k] = get_minutes(P.off[k], P.c.off[k]);
        P.c.lock[k] = get_minutes(P.lock[k], P.c.lock[k]);
        P.c.sleep[k] = get_minutes(P.sleep[k], P.c.sleep[k]);
        P.c.lid[k] = sx_dropdown_get(P.lid[k]);
        P.c.saver_lock[k] = sx_check_get(P.saver_lock[k]);
    }
    P.c.dim_to = DIM_TO[sx_dropdown_get(P.dim_to)];
    P.c.button = sx_dropdown_get(P.button);
    P.c.low_warn = WARN[sx_dropdown_get(P.warn)];
    P.c.low_sleep = LOW[sx_dropdown_get(P.low)];
    P.c.lock_sleep = sx_check_get(P.lock_sleep);
    P.c.login_light = LIGHT[sx_dropdown_get(P.login_light)];
    P.c.charge_limit = LIMIT[sx_dropdown_get(P.limit_dd)];
    int ok = power_conf_save(&P.c);
    if (ok && !P.c.charge_limit && boot_on() && !P.boot_busy)
        boot_set(form_window(f)->app, 0);   /* "as it is": not at boot either */
    else
        boot_show();
    snprintf(msg, (size_t) len, "%s", ok ? _("Saved: slynx-power goes by it at once.")
                                          : _("Couldn't write ~/.config/slynx/power."));
    return ok;
}

static SxWidget *dropdown(SxWindow *win, const char *const *names, int n)
{
    SxWidget *d = sx_dropdown_new(win, names, n, 0);
    sx_widget_on_change(d, on_change, NULL);
    return d;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    for (int i = 0; i < N_MIN; i++)
        P.min_names[i] = minutes_text(MINUTES[i], P.min_text[i], sizeof P.min_text[i]);

    P.lid_here = lid_present();
    form_group(f, G_BAT);               /* no battery (a desktop): no Battery section at all */
    form_heading(f, N_("Battery"));
    P.charge = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Charge"), P.charge);
    P.energy = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Energy"), P.energy);
    form_group(f, G_HEALTH);
    P.health = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Health"), P.health);
    form_group(f, G_RATE);
    P.rate = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Now"), P.rate);
    form_group(f, G_BAT);
    P.limit = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Now"), P.limit);
    static const char *const LIMIT_N[] = { N_("as it is"), N_("100 % (full)"), "90 %", "80 %", "70 %", "60 %" };
    P.limit_dd = dropdown(win, LIMIT_N, 6);
    form_row(f, N_("Charge up to"), P.limit_dd);
    P.token = form_token(f);
    P.boot = sx_toggle_new(win, _("Also at boot"), 0);
    sx_widget_on_change(P.boot, on_boot, NULL);
    form_row(f, NULL, P.boot);
    form_text(f, N_("20 to 80 % ages slowest"));

    form_group(f, G_LIGHT);
    form_heading(f, N_("Screen"));
    P.light = sx_slider_new(win, 1, 100, 50, "%");
    sx_widget_on_change(P.light, on_light, NULL);
    form_row(f, N_("Brightness"), P.light);
    static const char *const LIGHT_N[] = { N_("as it is"), "5 %", "10 %", "20 %", "30 %", "40 %", "50 %", "60 %",
                                           "70 %", "80 %", "90 %", "100 %" };
    P.login_light = dropdown(win, LIGHT_N, 12);
    form_row(f, N_("At login"), P.login_light);
    static const char *const DIM_N[] = { "10 %", "20 %", "30 %", "50 %", "70 %" };
    P.dim_to = dropdown(win, DIM_N, 5);
    form_row(f, N_("Dim to"), P.dim_to);
    form_slynx_only(f);                 /* (the brightness itself: everywhere) */
    form_group(f, 0);

    form_column(f, 1);                  /* the right column, as in Appearance */
    form_slynx_only(f);                 /* slynx-power's part; another desktop has its own */
    static const char *const WHERE[] = { N_("Plugged in"), N_("On battery") };
    for (int k = 0; k < 2; k++) {
        /* a laptop: plugged in and on battery; a desktop only ever runs plugged in, so it gets one
         * set under a heading of its own (the same settings as "Plugged in") */
        form_group(f, G_BAT);
        form_heading(f, WHERE[k]);
        if (k == 0) {
            form_group(f, G_NOBAT);
            form_heading(f, N_("Idle"));
        }
        form_group(f, k == 0 ? 0 : G_BAT);
        P.saver[k] = dropdown(win, P.min_names, N_MIN);     /* what it shows: Programs → slynxsaver */
        sx_widget_on_change(P.saver[k], on_saver, NULL);
        form_row(f, N_("Screensaver after"), P.saver[k]);
        P.saver_lock[k] = sx_check_new(win, _("Screensaver at once when locked by hand"), 1);
        sx_widget_on_change(P.saver_lock[k], on_change, NULL);
        sx_widget_tip(P.saver_lock[k], _("The screensaver covers the lock screen immediately. A key or the mouse shows the password field."));
        form_row(f, NULL, P.saver_lock[k]);
        P.dim[k] = dropdown(win, P.min_names, N_MIN);
        form_group(f, k == 0 ? G_LIGHT : G_DIM_BAT);
        form_row(f, N_("Dim the screen after"), P.dim[k]);
        form_group(f, k == 0 ? 0 : G_BAT);
        P.off[k] = dropdown(win, P.min_names, N_MIN);
        form_row(f, N_("Screen off after"), P.off[k]);
        P.lock[k] = dropdown(win, P.min_names, N_MIN);
        form_row(f, N_("Lock after"), P.lock[k]);
        P.sleep[k] = dropdown(win, P.min_names, N_MIN);
        form_row(f, N_("Sleep after"), P.sleep[k]);
        static const char *const LID[] = { N_("sleep"), N_("lock, screen off"), N_("nothing"), N_("shut down") };
        P.lid[k] = dropdown(win, LID, 4);
        form_group(f, k == 0 ? G_LID : G_BAT);     /* no lid: nothing about closing it */
        form_row(f, N_("Closing the lid"), P.lid[k]);
        form_group(f, 0);
    }

    form_column(f, 0);
    form_heading(f, N_("Power button & sleep"));
    form_slynx_only(f);
    static const char *const BTN[] = { N_("ask what to do"), N_("sleep"), N_("shut down") };
    P.button = dropdown(win, BTN, 3);
    form_row(f, N_("Power button"), P.button);
    form_group(f, G_ACPID);
    form_text(f, N_("acpid takes the power key. Fix in /etc/acpi/acpi_handler.sh: \"power) /sbin/init 0\" → \"power) logger power key\", then /etc/rc.d/rc.acpid restart"));
    form_group(f, G_BAT);               /* the battery's warnings: a laptop's only */
    static const char *const WARN_N[] = { "5 %", "10 %", "15 %", "20 %", "25 %" };
    P.warn = dropdown(win, WARN_N, 5);
    form_row(f, N_("Battery low: a warning at"), P.warn);
    static const char *const LOW_N[] = { N_("never"), "2 %", "3 %", "5 %", "10 %" };
    P.low = dropdown(win, LOW_N, 5);
    form_row(f, N_("Sleep at"), P.low);
    form_group(f, 0);                   /* locking before a sleep: desktops too */
    P.lock_sleep = sx_check_new(win, _("Lock before sleep"), 1);
    sx_widget_on_change(P.lock_sleep, on_change, NULL);
    form_row(f, NULL, P.lock_sleep);
    form_group(f, 0);
}

const SysPage page_power = {
    .area = N_("System"), .name = N_("Power"), .id = "system/power",
    .words = "power battery energy brightness screen sleep suspend lock lid button idle dim charge limit "
             "screensaver laptop backlight boot login",
    .about = "The battery, the screen's brightness, and what happens when you leave the computer alone, "
                "close the lid or press the power button.",

    .build = build, .load = load, .apply = apply,
};
