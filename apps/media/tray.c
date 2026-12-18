/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia in the tray (lib/tray.c), only while it records: a red dot (a red ring while paused; a thin
 * ring with a small dot while the replay buffer keeps the last seconds), so it's always to be seen that
 * something records. A click stops the recording (saved, as with Stop), or saves the replay
 * buffer; the middle button brings slynxmedia to the front. When nothing records, the icon goes. */
#include "media.h"
#include "slynx.h"
#include <stdlib.h>

static int STATE;                       /* TRAY_* now */
static SxWindow *WIN;

/* ---- the picture: a red dot, or a red ring while paused ---- */
static uint8_t *picture(SxApp *a, int size)
{
    (void) a;
    int paused = STATE == TRAY_PAUSED, replay = STATE == TRAY_REPLAY;
    uint8_t *out = calloc((size_t) size * (size_t) size, 4);
    if (!out)
        return NULL;
    double c = (size - 1) / 2.0, r = size * 0.36, ring = size * 0.11;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            /* a few samples a pixel: a smooth edge */
            int in = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    double dx = x + (sx + 0.5) / 4 - 0.5 - c, dy = y + (sy + 0.5) / 4 - 0.5 - c;
                    double d = dx * dx + dy * dy;
                    if (replay)         /* a thin ring, a small dot */
                        in += (d <= r * r && d >= (r - ring * 0.6) * (r - ring * 0.6)) || d <= r * r * 0.16;
                    else
                        in += paused ? d <= r * r && d >= (r - ring) * (r - ring) : d <= r * r;
                }
            uint8_t *o = out + ((size_t) y * (size_t) size + (size_t) x) * 4;
            o[0] = (uint8_t) (in * 255 / 16), o[1] = 0xe5, o[2] = 0x39, o[3] = 0x35;    /* #e53935 */
        }
    return out;
}

static const char *title(void)
{
    return STATE == TRAY_PAUSED   ? _("slynxmedia: paused")
         : STATE == TRAY_REPLAY ? _("slynxmedia: keeping the last seconds")
                                  : _("slynxmedia: recording");
}

static const char *text(void)
{
    return STATE == TRAY_REPLAY ? _("Click: save them") : _("Click: stop and save");
}

static SxWindow *window(void)
{
    return WIN;
}

void media_tray_init(SxApp *app, SxWindow *win, void (*click)(void))
{
    WIN = win;
    sx_tray_start(app, &(SxTrayItem) { .id = "slynxmedia", .category = "ApplicationStatus", .title = title, .text = text,
                                       .draw = picture, .click = click, .window = window });
}

void media_tray_set(int state)
{
    if (state == STATE)
        return;
    int was = STATE;
    STATE = state;
    if (state == TRAY_NONE || was == TRAY_NONE)
        sx_tray_show(state != TRAY_NONE);
    else
        sx_tray_changed();
}
