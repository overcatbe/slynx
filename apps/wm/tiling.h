/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tiling templates: a workspace may have one (slynxsys → Appearance → Screen).
 * Six shapes, their dividers where you put them, a program per zone.
 * Only the reading and the arithmetic live here; slynx-wm (wm.c) puts the windows. */
#ifndef SLYNX_TILING_H
#define SLYNX_TILING_H

#include "slynx.h"

#define TILE_MAX_DESKS 8
#define TILE_MAX_ZONES 4

enum { TILE_NONE, TILE_HALVES, TILE_VHALVES, TILE_THIRDS, TILE_QUAD, TILE_LEFT2, TILE_RIGHT2, TILE_KINDS };

typedef struct {
    int kind;                           /* TILE_NONE: a free workspace (chaos) */
    double a, b;                        /* the dividers, 0 … 1 (thirds: both; 2×2, left2, right2: a across, b down) */
    int gap_pt, gap;                    /* between the zones and round them (0 none): as set, and in pixels here */
    char app[TILE_MAX_ZONES][128];      /* each zone's program (desktop file id), "" none */
    char dir[TILE_MAX_ZONES][256];      /* its folder (terminals), "" none */
    SxProgram *prog[TILE_MAX_ZONES];    /* the program read, NULL: not installed / none */
} TileDesk;

extern TileDesk TILES[TILE_MAX_DESKS];

void tiling_load(SxApp *a);                 /* ~/.config/slynx/wm again: tiling-N, tiling-N-zoneM */
int tiling_zones(int desk);             /* how many zones workspace desk (0 …) has; 0: free */
/* zone z of desk inside the work area (ax, ay, aw, ah) */
void tiling_rect(int desk, int z, int ax, int ay, int aw, int ah, int *x, int *y, int *w, int *h);
/* the first zone of desk whose program a window of this WM_CLASS is, -1 none */
int tiling_zone_for(int desk, const char *cls, const char *inst, int start);

#endif
