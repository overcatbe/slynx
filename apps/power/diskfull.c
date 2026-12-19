/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A disk getting full: a notification when one passes what slynxsys → System → Disks says (disks: warn,
 * 90 % as it comes; 0 never). Once for each disk: ~/.cache/slynx/disks-full keeps which were told, so
 * the next login doesn't tell again; it's told anew after it was FORGET % below. */
#define _GNU_SOURCE
#include "slynx.h"
#include "power.h"
#include "sysinfo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FORGET 2

static int told(const char *list, const char *dir)
{
    size_t l = strlen(dir);
    for (const char *s = list; (s = strstr(s, dir)); s += l)
        if ((s == list || s[-1] == '\n') && s[l] == '\n')
            return 1;
    return 0;
}

void disk_full_check(void (*notify)(const char *summary, const char *body))
{
    int warn = sx_setting_int("disks", "warn", 90, 0, 99);
    if (!warn)
        return;
    const char *home = getenv("HOME");
    char path[1100], was[32768] = "", now[32768] = "";
    snprintf(path, sizeof path, "%s/.cache/slynx", home ? home : "");
    sx_mkdirs(path, 0755);
    snprintf(path, sizeof path, "%s/.cache/slynx/disks-full", home ? home : "");
    FILE *f = fopen(path, "re");
    if (f) {
        was[fread(was, 1, sizeof was - 1, f)] = 0;
        fclose(f);
    }
    static HwMount m[HW_MOUNTS];
    int n = hw_mounts(m, HW_MOUNTS);
    for (int i = 0; i < n; i++) {
        long long all = m[i].used + m[i].free;
        /* a CD, a system image: full as they are made */
        if (all <= 0 || !strcmp(m[i].type, "iso9660") || !strcmp(m[i].type, "udf") || !strcmp(m[i].type, "squashfs"))
            continue;
        int pct = (int) ((m[i].used * 100 + all - 1) / all), known = told(was, m[i].dir);
        if (pct < (known ? warn - FORGET : warn))
            continue;
        size_t l = strlen(now);
        if (snprintf(now + l, sizeof now - l, "%s\n", m[i].dir) >= (int) (sizeof now - l))
            now[l] = 0;
        if (known)
            continue;
        char body[1400];
        snprintf(body, sizeof body, _("%s is %d %% full, %.1f GB are free. What's on it: slynxsys, System, Disks."),
                 m[i].dir, pct, m[i].free / 1073741824.0);
        notify(_("Disk nearly full"), body);
    }
    if (strcmp(was, now) && (f = fopen(path, "we"))) {
        fputs(now, f);
        fclose(f);
    }
}
