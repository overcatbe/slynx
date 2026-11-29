/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* control.conf: one "launcher = <desktop file id>" line per program, in the order they show. */
#include "slynx.h"
#include "launchers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void path(char *out, size_t n)
{
    sx_config_path("slynx/control.conf", out, n);
}

int launchers_load(char ids[][256], int max)
{
    char p[1024], line[600];
    path(p, sizeof p);
    FILE *f = fopen(p, "r");
    int n = 0;
    while (f && n < max && fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        if (strncmp(s, "launcher", 8))
            continue;
        s += 8;
        while (*s == ' ' || *s == '\t' || *s == '=')
            s++;
        s[strcspn(s, " \t\r\n")] = 0;
        if (*s)
            snprintf(ids[n++], 256, "%s", s);
    }
    if (f)
        fclose(f);
    return n;
}

int launchers_save(char ids[][256], int n)
{
    char p[1024], tmp[1100];
    path(p, sizeof p);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", p);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        mkdir(dir, 0755);
    }
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynx: the programs pinned to slynxcontrol, in this order\n"
               "# (slynxsys → Desktop → slynxcontrol writes this)\n");
    for (int i = 0; i < n; i++)
        fprintf(f, "launcher = %s\n", ids[i]);
    return fclose(f) == 0 && rename(tmp, p) == 0;
}
