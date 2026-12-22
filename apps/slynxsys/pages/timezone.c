/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Appearance → Language & locale: the time zone, the whole computer's.
 *
 * It's what /etc/localtime links to; the names come from the tz database (zone.tab, and UTC). Another one
 * can be typed too ("Etc/GMT+2") if its file is there. Under it: the time in that zone now. Apply hands it
 * to slynx-roothelper (timezone.c there), which asks for root's password; then every open slynx program
 * takes the new zone, other programs when they start again. */
#include "../sys.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ZONES "/usr/share/zoneinfo/"

static struct {
    SysForm *form;
    SxWidget *field, *now;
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

/* as slynx-roothelper checks it, which decides */
static int zone_there(const char *z)
{
    char p[300];
    if (!isupper((unsigned char) *z) || strlen(z) > 64 || strstr(z, ".."))
        return 0;
    snprintf(p, sizeof p, ZONES "%s", z);
    FILE *f = fopen(p, "rb");
    char magic[4] = "";
    int ok = f && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "TZif", 4);
    if (f)
        fclose(f);
    return ok;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

/* zone.tab's third column, by name, and UTC */
static int zones(char ***out)
{
    static char **list;
    static int n;
    if (!list) {
        int max = 700;
        list = calloc((size_t) max, sizeof *list);
        FILE *f = list ? fopen(ZONES "zone.tab", "re") : NULL;
        char l[512], name[128];
        if (list)
            list[n++] = strdup("UTC");
        while (f && n < max && fgets(l, sizeof l, f))
            if (*l != '#' && sscanf(l, "%*s %*s %127s", name) == 1)
                list[n++] = strdup(name);
        if (f)
            fclose(f);
        if (n)
            qsort(list, (size_t) n, sizeof *list, by_name);
    }
    *out = list;
    return n;
}

static void typed(char *out, size_t n)
{
    const char *t = Z.field ? sx_entry_get(Z.field) : "";
    while (*t == ' ')
        t++;
    snprintf(out, n, "%s", t);
    for (size_t l = strlen(out); l && out[l - 1] == ' ';)
        out[--l] = 0;
}

/* the time in the zone typed */
static void show_now(void)
{
    char z[128], line[200] = "";
    typed(z, sizeof z);
    if (zone_there(z)) {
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
    } else if (*z) {
        snprintf(line, sizeof line, "%s", _("There is no such time zone."));
    }
    sx_label_set(Z.now, line);
}

int timezone_changed(void)
{
    char z[128];
    if (!Z.form || !Z.field)
        return 0;
    typed(z, sizeof z);
    return strcmp(z, Z.was) != 0;
}

void timezone_revert(void)
{
    if (!Z.form || !Z.field || !timezone_changed())
        return;
    sx_entry_set(Z.field, Z.was);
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
    typed(Z.wanted, sizeof Z.wanted);
    if (!zone_there(Z.wanted)) {
        snprintf(msg, (size_t) len, "%s", _("There is no such time zone."));
        return 0;
    }
    if (Z.pid) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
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
    Z.field = Z.now = NULL;
}

void timezone_build(SysForm *f)
{
    SxWindow *win = form_window(f);
    char **list;
    int n = zones(&list);
    Z.form = f;
    read_zone();
    form_heading(f, N_("Time zone"));
    Z.field = sx_entry_new(win, Z.was, _("a time zone"));
    sx_entry_chars(Z.field, 34);
    sx_entry_live(Z.field, 1);
    sx_widget_on_change(Z.field, on_zone, NULL);
    form_line(f, N_("Zone"), &Z.field, 1);
    if (n > 0) {
        SxSuggest *sg = sx_suggest_new(win, (const char *const *) list, n);
        sx_suggest_attach(sg, Z.field, NULL, NULL);
    }
    Z.now = sx_label_new(win, "", SX_LABEL_DIM);
    form_line_left(f, &Z.now, 1);
    show_now();
    form_text(f, N_("For the whole computer, with the root password."));
}
