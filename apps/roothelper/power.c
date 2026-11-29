/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper charge-limit N: the battery charges up to N % (50 … 100), written into
 * /sys/class/power_supply/<battery>/charge_control_end_threshold (slynx-power, at each login).
 *
 * polkit's action org.slynx.root.charge-limit (data/polkit/org.slynx.root.policy) lets the person
 * at the computer do it without a password. It takes nothing but a number in that range, so it
 * can't be used for anything else. The kernel forgets the limit at every start; slynx-power sets
 * it again at each login. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "roothelper.h"

int charge_limit(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "use: slynx-roothelper charge-limit 50…100\n");
        return 2;
    }
    char *end;
    long n = strtol(argv[2], &end, 10);
    if (*end || n < 50 || n > 100) {
        fprintf(stderr, "slynx-roothelper: the limit is 50 … 100\n");
        return 2;
    }
    DIR *d = opendir("/sys/class/power_supply");
    if (!d)
        return 1;
    struct dirent *e;
    int done = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strchr(e->d_name, '/'))
            continue;
        char type[32] = "", path[512];
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", e->d_name);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        if (!fgets(type, sizeof type, f))
            type[0] = 0;
        fclose(f);
        if (strncmp(type, "Battery", 7))
            continue;
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/charge_control_end_threshold", e->d_name);
        f = fopen(path, "w");
        if (!f)
            continue;
        fprintf(f, "%ld\n", n);
        if (fclose(f) == 0)
            done++;
    }
    closedir(d);
    if (!done) {
        fprintf(stderr, "slynx-roothelper: no battery here takes a charge limit\n");
        return 1;
    }
    return 0;
}
