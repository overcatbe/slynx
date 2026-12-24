/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Appearance → Language & locale: the time zone, the whole computer's.
 *
 * It's what /etc/localtime links to; the names come from the tz database (zone.tab, and UTC), and the computer's
 * own when it's another one ("Etc/GMT+2"). The open list has a search field (libslynx: every long dropdown). Under it: the time in that zone now. Apply hands it
 * to slynx-roothelper (timezone.c there), which asks for root's password; then every open slynx program
 * takes the new zone, other programs when they start again. */
#include "../sys.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ZONES "/usr/share/zoneinfo/"

static struct {
    SysForm *form;
    SxWidget *pick, *now;
    char **zone;                    /* the list's zones, as the tz database writes them */
    int n;
    char was[128];                  /* the computer's, "" when /etc/localtime isn't a link into ZONES */
    char wanted[128];               /* being set */
    pid_t pid;
} Z;

static void read_zone(void)
{
    char to[PATH_MAX];
    ssize_t n = readlink("/etc/localtime", to, sizeof to - 1);
    Z.was[0] = 0;
    if (n <= 0)
        return;
    to[n] = 0;
    char *p = strstr(to, "zoneinfo/");
    if (p)
        snprintf(Z.was, sizeof Z.was, "%s", p + strlen("zoneinfo/"));
}

static int by_name(const void *a, const void *b)
{
    const char *x = *(char *const *) a, *y = *(char *const *) b;
    int ux = !strcmp(x, "UTC"), uy = !strcmp(y, "UTC");
    return ux || uy ? uy - ux : strcmp(x, y);
}

/* the zones to pick: zone.tab's third column, UTC first, and the computer's own if it isn't among them */
static void read_zones(void)
{
    for (int i = 0; i < Z.n; i++)
        free(Z.zone[i]);
    free(Z.zone);
    Z.n = 0;
    int max = 800, own = 0;
    Z.zone = calloc((size_t) max, sizeof *Z.zone);
    if (!Z.zone)
        return;
    Z.zone[Z.n++] = strdup("UTC");
    FILE *f = fopen(ZONES "zone.tab", "re");
    char l[512], name[128];
    while (f && Z.n < max - 1 && fgets(l, sizeof l, f))
        if (*l != '#' && sscanf(l, "%*s %*s %127s", name) == 1)
            Z.zone[Z.n++] = strdup(name);
    if (f)
        fclose(f);
    for (int i = 0; i < Z.n; i++)
        own |= !strcmp(Z.zone[i], Z.was);
    if (!own && Z.was[0])
        Z.zone[Z.n++] = strdup(Z.was);
    qsort(Z.zone, (size_t) Z.n, sizeof *Z.zone, by_name);
}

/* "America/New_York" as people read it: "America / New York" */
static char *readable(const char *zone)
{
    char *s = malloc(3 * strlen(zone) + 1), *o = s;
    for (const char *p = zone; s && *p; p++) {
        if (*p == '/')
            o += sprintf(o, " / ");
        else
            *o++ = *p == '_' ? ' ' : *p;
    }
    if (s)
        *o = 0;
    return s;
}

static int index_of(const char *zone)
{
    for (int i = 0; i < Z.n; i++)
        if (!strcmp(Z.zone[i], zone))
            return i;
    return -1;
}

/* the one picked; "" none */
static const char *picked(void)
{
    int i = Z.pick ? sx_dropdown_get(Z.pick) : -1;
    return i >= 0 && i < Z.n ? Z.zone[i] : "";
}

/* the time in the zone picked */
static void show_now(void)
{
    const char *z = picked();
    char line[200] = "";
    if (*z) {
        const char *old = getenv("TZ");
        char *keep = old ? strdup(old) : NULL, when[32], off[16];
        time_t t = time(NULL);
        struct tm tm;
        setenv("TZ", z, 1);
        tzset();
        localtime_r(&t, &tm);
        strftime(when, sizeof when, sx_hours12() ? "%I:%M %p" : "%H:%M", &tm);
        strftime(off, sizeof off, "%z", &tm);
        if (keep)
            setenv("TZ", keep, 1);
        else
            unsetenv("TZ");
        tzset();
        free(keep);
        /* TRANSLATORS: the time in the time zone picked, and how far it is from UTC: "Now 19:12 there, UTC+0200" */
        snprintf(line, sizeof line, _("Now %s there, UTC%s"), when, off);
    }
    sx_label_set(Z.now, line);
}

int timezone_changed(void)
{
    return Z.form && *picked() && strcmp(picked(), Z.was) != 0;
}

void timezone_revert(void)
{
    if (!timezone_changed())
        return;
    sx_dropdown_set(Z.pick, index_of(Z.was));
    show_now();
}

static void on_zone(SxWidget *w, void *data)
{
    (void) w; (void) data;
    show_now();
    if (timezone_changed())
        form_changed(Z.form);
}

static void zone_done(SxApp *app, int code, const char *out, void *data)
{
    (void) data;
    char m[400];
    Z.pid = 0;
    sys_root_said(code, out, _("Time zone set"), _("Time zone not set"), m, sizeof m);
    read_zone();
    if (code == 0)
        sx_settings_tell(app, "timezone");      /* every open slynx program, this one too */
    else
        timezone_revert();
    sys_status(m);
    language_again();                   /* another language was applied with it: now */
}

/* Apply: 1 started (or nothing to do) */
int timezone_apply(char *msg, int len)
{
    if (!timezone_changed())
        return 1;
    if (Z.pid) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    snprintf(Z.wanted, sizeof Z.wanted, "%s", picked());
    const char *args[] = { "timezone", Z.wanted, NULL };
    Z.pid = sys_root(args, NULL, zone_done, NULL);
    if (Z.pid < 0) {
        Z.pid = 0;
        snprintf(msg, (size_t) len, "%s", _("Couldn't ask for the root password."));
        return 0;
    }
    snprintf(msg, (size_t) len, "%s", _("Applying … (root password needed)"));
    return 1;
}

int timezone_busy(void)
{
    return Z.pid > 0;
}

void timezone_gone(void)
{
    Z.form = NULL;
    Z.pick = Z.now = NULL;
}

void timezone_build(SysForm *f)
{
    SxWindow *win = form_window(f);
    Z.form = f;
    read_zone();
    read_zones();
    form_heading(f, N_("Time zone"));
    char **names = calloc((size_t) Z.n + 1, sizeof *names);
    for (int i = 0; names && i < Z.n; i++)
        names[i] = readable(Z.zone[i]);
    Z.pick = sx_dropdown_new(win, (const char *const *) names, names ? Z.n : 0, index_of(Z.was));
    for (int i = 0; names && i < Z.n; i++)
        free(names[i]);
    free(names);
    sx_widget_on_change(Z.pick, on_zone, NULL);
    form_row(f, N_("Zone"), Z.pick);
    Z.now = sx_label_new(win, "", SX_LABEL_DIM);
    form_line_left(f, &Z.now, 1);
    show_now();
    form_text(f, N_("For the whole computer, with the root password."));
}
