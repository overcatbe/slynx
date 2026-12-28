/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The gallery's sizes as slynxsys has them (thumbnail-size), pt. Ctrl+wheel in the gallery sets any
 * between (thumbnail-size-pt), and thumbnail-size to the nearest of these: slynxsys shows that one. The
 * two don't fit together: another size was chosen in slynxsys since, and that one counts */
#ifndef SLYNX_TILES_H
#define SLYNX_TILES_H
#include <stdlib.h>
#include <string.h>

static const struct { const char *name; int pt; } TILES[] = { { "tiny", 48 }, { "small", 75 }, { "medium", 150 }, { "large", 300 } };
#define N_TILES (int) (sizeof TILES / sizeof TILES[0])

static inline int tile_nearest(int pt)
{
    int best = 0;
    for (int i = 1; i < N_TILES; i++)
        if (abs(TILES[i].pt - pt) < abs(TILES[best].pt - pt))
            best = i;
    return best;
}

static inline int tile_named(const char *name)  /* not set, or unknown: medium */
{
    for (int i = 0; name && i < N_TILES; i++)
        if (!strcmp(name, TILES[i].name))
            return i;
    return 2;
}
#endif
