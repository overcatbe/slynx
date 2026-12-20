/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Is a drive a USB stick or an SD card? One answer for slynxdisk (what it lists) and slynx-roothelper (what it
 * writes to), so the two never disagree. name: "sdb", "mmcblk0" */
#ifndef SLYNX_STICK_H
#define SLYNX_STICK_H
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int stick_says(const char *path, const char *what)
{
    char v[64] = "";
    FILE *f = fopen(path, "re");
    int ok = f && fgets(v, sizeof v, f) != NULL;
    if (f)
        fclose(f);
    v[strcspn(v, " \n")] = 0;
    return ok && !strcmp(v, what);
}

static int is_stick(const char *name)
{
    char p[300], real[PATH_MAX];
    snprintf(p, sizeof p, "/sys/block/%s", name);
    if (!realpath(p, real))
        return 0;
    if (!strncmp(name, "mmcblk", 6)) {      /* an SD card, never the computer's own eMMC */
        snprintf(p, sizeof p, "/sys/block/%s/device/type", name);
        return stick_says(p, "SD");
    }
    snprintf(p, sizeof p, "/sys/block/%s/removable", name);
    return stick_says(p, "1") || strstr(real, "/usb") != NULL;
}

#endif
