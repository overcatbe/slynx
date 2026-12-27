/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tiling templates, read from ~/.config/slynx/wm (written by slynxsys):
 *
 *   tiling-2 = 2x2 0.62 0.45                      workspace 2: four zones, dividers at 62 % / 45 %
 *   tiling-2-zone1 = slynxterm.desktop ~/Projects  zone 1: its program, a folder if wanted
 *   tiling-2-gap-pt = 6                            pt between the zones and round them (0 none)
 *
 * Shapes: halves (left | right), vhalves (top over bottom), thirds (three columns), 2x2,
 * left2 (two on the left, one on the right), right2 (one on the left, two on the right).
 * Zones count left to right, then top to bottom; left2 and right2 column by column.
 * No line: the workspace is free. */
#include "tiling.h"
#include <stdio.h>
#include <string.h>

TileDesk TILES[TILE_MAX_DESKS];

static double clamp(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void free_desk(TileDesk *t)
{
    for (int z = 0; z < TILE_MAX_ZONES; z++)
        if (t->prog[z])
            sx_program_free(t->prog[z]);
    memset(t, 0, sizeof *t);
}

void tiling_load(SxApp *sx)
{
    SxProgram **all = NULL;
    int n_all = 0;
    for (int d = 0; d < TILE_MAX_DESKS; d++) {
        TileDesk *t = &TILES[d];
        free_desk(t);
        char key[32], kind[16] = "";
        snprintf(key, sizeof key, "tiling-%d", d + 1);
        const char *v = sx_setting_get("wm", key);
        double a = -1, b = -1;
        if (!v || sscanf(v, "%15s %lf %lf", kind, &a, &b) < 1)
            continue;
        if (!strcmp(kind, "halves"))
            t->kind = TILE_HALVES;
        else if (!strcmp(kind, "vhalves"))
            t->kind = TILE_VHALVES;
        else if (!strcmp(kind, "thirds"))
            t->kind = TILE_THIRDS;
        else if (!strcmp(kind, "2x2"))
            t->kind = TILE_QUAD;
        else if (!strcmp(kind, "left2"))
            t->kind = TILE_LEFT2;
        else if (!strcmp(kind, "right2"))
            t->kind = TILE_RIGHT2;
        else
            continue;                   /* "none" or unknown: free */
        if (t->kind == TILE_THIRDS) {   /* two dividers, each zone at least 10 % */
            t->a = a < 0 ? 1.0 / 3 : clamp(a, 0.1, 0.8);
            t->b = b < 0 ? 2.0 / 3 : clamp(b, t->a + 0.1, 0.9);
        } else {
            t->a = a < 0 ? 0.5 : clamp(a, 0.1, 0.9);
            t->b = b < 0 ? 0.5 : clamp(b, 0.1, 0.9);
        }
        snprintf(key, sizeof key, "tiling-%d-gap", d + 1);
        int px = sx_setting_int("wm", key, 0, 0, 32);       /* px until 0.5.4 */
        snprintf(key, sizeof key, "tiling-%d-gap-pt", d + 1);
        t->gap_pt = sx_setting_int("wm", key, px ? (int) (sx_to_pt(sx, px) + 0.5) : 0, 0, 24);
        t->gap = sx_pt(sx, t->gap_pt);
        for (int z = 0; z < tiling_zones(d); z++) {
            snprintf(key, sizeof key, "tiling-%d-zone%d", d + 1, z + 1);
            const char *zv = sx_setting_get("wm", key);
            if (!zv)
                continue;
            char app[128] = "", dir[256] = "";
            if (sscanf(zv, "%127s %255[^\n]", app, dir) < 1)
                continue;
            snprintf(t->app[z], sizeof t->app[z], "%s", app);
            snprintf(t->dir[z], sizeof t->dir[z], "%s", dir);
            if (!all)
                all = sx_programs_load(&n_all);
            for (int i = 0; i < n_all; i++)
                if (!strcmp(all[i]->id, app)) {   /* a copy of its own: several zones may share one */
                    t->prog[z] = sx_program_read(all[i]->file);
                    break;
                }
        }
    }
    if (all)
        sx_programs_free(all, n_all);
}

int tiling_zones(int desk)
{
    if (desk < 0 || desk >= TILE_MAX_DESKS)
        return 0;
    static const int N[TILE_KINDS] = { 0, 2, 2, 3, 4, 3, 3 };
    return N[TILES[desk].kind];
}

void tiling_rect(int desk, int z, int ax, int ay, int aw, int ah, int *x, int *y, int *w, int *h)
{
    const TileDesk *t = &TILES[desk];
    /* the gap: half of it round the whole area, half round each zone: so a full gap between
     * zones and at the edges alike */
    int g = t->gap, h1 = g / 2;
    ax += h1, ay += h1, aw -= g, ah -= g;
    int xa = (int) (aw * t->a + 0.5), xb = (int) (aw * t->b + 0.5);   /* the dividers in pixels */
    int ya = (int) (ah * t->a + 0.5), yb = (int) (ah * t->b + 0.5);
    *x = ax, *y = ay, *w = aw, *h = ah;
    switch (t->kind) {
    case TILE_HALVES:
        if (z == 0)
            *w = xa;
        else
            *x = ax + xa, *w = aw - xa;
        break;
    case TILE_VHALVES:
        if (z == 0)
            *h = ya;
        else
            *y = ay + ya, *h = ah - ya;
        break;
    case TILE_THIRDS:
        if (z == 0)
            *w = xa;
        else if (z == 1)
            *x = ax + xa, *w = xb - xa;
        else
            *x = ax + xb, *w = aw - xb;
        break;
    case TILE_QUAD:
        *x = z % 2 ? ax + xa : ax;
        *w = z % 2 ? aw - xa : xa;
        *y = z / 2 ? ay + yb : ay;
        *h = z / 2 ? ah - yb : yb;
        break;
    case TILE_LEFT2:                    /* 1 over 2, 3 beside them */
        if (z == 2)
            *x = ax + xa, *w = aw - xa;
        else
            *w = xa, *y = z ? ay + yb : ay, *h = z ? ah - yb : yb;
        break;
    case TILE_RIGHT2:                   /* 1, beside it 2 over 3 */
        if (z == 0)
            *w = xa;
        else
            *x = ax + xa, *w = aw - xa, *y = z == 2 ? ay + yb : ay, *h = z == 2 ? ah - yb : yb;
        break;
    }
    *x += h1, *y += h1, *w -= g, *h -= g;
    if (*w < 1)
        *w = 1;
    if (*h < 1)
        *h = 1;
}

int tiling_zone_for(int desk, const char *cls, const char *inst, int start)
{
    for (int z = start; z < tiling_zones(desk); z++)
        if (TILES[desk].prog[z] && sx_program_is_class(TILES[desk].prog[z], cls, inst))
            return z;
    return -1;
}
