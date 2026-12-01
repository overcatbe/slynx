/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcap: an Xorg extension module that caps how often a window may show a new frame, before
 * the frame is drawn: a program never renders more than its budget, so it can't occupy the iGPU
 * before it's held back.
 *
 * Every program shows its finished frames through Present (Mesa's GLX and Vulkan send each swap as a
 * PresentPixmap request). This module takes over Present's entry in the server's request table, the
 * front door every request passes. A window over its budget has its PresentPixmap parked: the
 * request is put back and the program isn't read until its next slot, then a timer lets it go on.
 * Nothing is dropped; the program's frames are held up, and since Mesa never gets more than 1-3
 * frames ahead of the server, it stops rendering meanwhile. The server itself throttles DRI2 swaps
 * and GrabServer the same way (ResetCurrentRequest, sequence--, IgnoreClient).
 *
 * The budget: a property _SLYNX_FPS (CARDINAL, frames a second) on the window or one of its
 * parents; slynx-wm sets it on each program's window (the focused one, the ones behind) when the
 * frame rate limit is switched on in slynxsys → Appearance → Screen. No property: no limit, the
 * request goes straight through as without this module. Switched off, slynx-wm takes them away.
 *
 * Loaded by /etc/X11/xorg.conf.d/50-slynxcap.conf (Section "Module", Load "slynxcap"). Built for
 * the xorg-server it's compiled against (21.1: extension ABI 10, 26: ABI 11); a server with another ABI
 * refuses to load it. It logs only "ready". The 30 s line per program (frames seen and held back) was
 * for testing and is off; build with -DSLYNXCAP_FRAME_LOG to have it again. */
#ifdef HAVE_XORG_CONFIG_H
#include <xorg-config.h>
#endif
#include <xorg-server.h>
#include <X11/X.h>
#include <X11/Xproto.h>
#include <X11/extensions/presentproto.h>
#include <X11/extensions/presenttokens.h>
#include "misc.h"
#include "os.h"
#include "dix.h"
#include "dixstruct.h"
#include "extnsionst.h"
#include "extension.h"
#include "windowstr.h"
#include "propertyst.h"
#include "client.h"
#include "xf86Module.h"
#include <stdint.h>
#include <string.h>

#ifdef SLYNXCAP_FRAME_LOG
#define FRAME_LOG_MS 30000
#endif

static int PRESENT_BASE = -1;
static int (*ORIG_PROC) (ClientPtr);
static int (*ORIG_SWAPPED) (ClientPtr);
static Atom FPS_ATOM;

/* per program (client): parked or not, its wake-up timer, what it did since the last log line */
static struct {
    ClientPtr client;           /* the one this slot belongs to (a client index is reused) */
    OsTimerPtr timer;
    int parked;
    unsigned seen, held;
} CL[MAXCLIENTS];

/* per window: when it may show its next frame */
#define N_WIN 1024
static struct {
    XID id;
    int client;                 /* index, for cleaning up */
    CARD64 next;                /* µs (GetTimeInMicros), 0 = free */
} WIN[N_WIN];

#ifdef SLYNXCAP_FRAME_LOG
static OsTimerPtr LOG_TIMER;
#endif

/* the window's budget: _SLYNX_FPS on it or a parent (a program draws into a child of its window,
 * Chromium does); 0 = none */
static unsigned budget_of(XID id)
{
    WindowPtr w;
    if (dixLookupWindow(&w, id, serverClient, DixReadAccess) != Success)
        return 0;
    for (; w; w = w->parent) {
        PropertyPtr p;
        if (dixLookupProperty(&p, w, FPS_ATOM, serverClient, DixReadAccess) == Success && p->format == 32 &&
            p->size >= 1)
            return *(CARD32 *) p->data;
    }
    return 0;
}

static int win_slot(XID id, int client)
{
    unsigned h = (unsigned) id * 2654435761u % N_WIN;
    int oldest = -1;
    CARD64 now = GetTimeInMicros();
    for (int k = 0; k < 16; k++) {
        int i = (int) ((h + (unsigned) k) % N_WIN);
        if (WIN[i].next && WIN[i].id == id)
            return i;
        if (!WIN[i].next || (now > WIN[i].next && now - WIN[i].next > 10000000))   /* free, or 10 s unused */
            if (oldest < 0)
                oldest = i;
    }
    if (oldest < 0)
        oldest = (int) (h % N_WIN);     /* all busy: take the first (it only loses its pacing once) */
    WIN[oldest].id = id;
    WIN[oldest].client = client;
    WIN[oldest].next = 0;
    return oldest;
}

static CARD32 wake(OsTimerPtr timer, CARD32 time, void *arg)
{
    (void) timer; (void) time;
    int i = (int) (intptr_t) arg;
    if (i >= 0 && i < MAXCLIENTS && CL[i].parked && CL[i].client && clients[i] == CL[i].client) {
        CL[i].parked = 0;
        AttendClient(CL[i].client);
    }
    return 0;
}

/* PresentPixmap: through, or parked until the window's next slot */
static int pace(ClientPtr client, int swapped)
{
    int (*orig) (ClientPtr) = swapped ? ORIG_SWAPPED : ORIG_PROC;
    if (client->req_len < bytes_to_int32(sizeof(xPresentPixmapReq)))
        return orig(client);
    xPresentPixmapReq *req = (xPresentPixmapReq *) client->requestBuffer;
    if (req->presentReqType != X_PresentPixmap)
        return orig(client);
    XID id = req->window;
    if (swapped)
        swapl(&id);
    int ci = client->index;
    if (ci < 0 || ci >= MAXCLIENTS)
        return orig(client);
    if (CL[ci].client != client) {      /* a new program in this slot */
        CL[ci].client = client;
        CL[ci].parked = 0;
        CL[ci].seen = CL[ci].held = 0;
    }
    unsigned fps = budget_of(id);
    if (fps == 0 || fps >= 1000)
        goto through;
    /* in µs: whole ms would make 60 into 62.5 (1000/60 = 16) */
    CARD64 now = GetTimeInMicros(), every = 1000000 / fps;
    int s = win_slot(id, ci);
    if (WIN[s].next > now) {
        /* too early: back into the queue, and not read again until its slot */
        ResetCurrentRequest(client);
        client->sequence--;
        IgnoreClient(client);
        CL[ci].parked = 1;
        CL[ci].held++;
        CARD32 ms = (CARD32) ((WIN[s].next - now + 999) / 1000);   /* the timer counts in ms: not before */
        CL[ci].timer = TimerSet(CL[ci].timer, 0, ms ? ms : 1, wake, (void *) (intptr_t) ci);
        return Success;
    }
    /* its slot: the next one an interval on (from the last slot while it keeps up: even pacing) */
    WIN[s].next = WIN[s].next && now - WIN[s].next < every ? WIN[s].next + every : now + every;
through:
    CL[ci].seen++;
    return orig(client);
}

static int proc_present(ClientPtr client)
{
    return pace(client, 0);
}

static int sproc_present(ClientPtr client)
{
    return pace(client, 1);
}

/* a program gone: its timer and its windows' pacing go too */
static void client_state(CallbackListPtr *list, void *closure, void *data)
{
    (void) list; (void) closure;
    NewClientInfoRec *info = data;
    ClientPtr client = info->client;
    if (client->clientState != ClientStateGone && client->clientState != ClientStateRetained)
        return;
    int ci = client->index;
    if (ci < 0 || ci >= MAXCLIENTS || CL[ci].client != client)
        return;
    if (CL[ci].timer)
        TimerFree(CL[ci].timer);
    CL[ci].timer = NULL;
    CL[ci].client = NULL;
    CL[ci].parked = 0;
    for (int i = 0; i < N_WIN; i++)
        if (WIN[i].next && WIN[i].client == ci)
            WIN[i].next = 0;
}

#ifdef SLYNXCAP_FRAME_LOG
/* every 30 s: who showed how many frames, how many were held back (only while something is held) */
static CARD32 log_tick(OsTimerPtr timer, CARD32 time, void *arg)
{
    (void) timer; (void) time; (void) arg;
    for (int i = 0; i < MAXCLIENTS; i++) {
        if (!CL[i].client || !CL[i].held) {
            CL[i].seen = CL[i].held = 0;
            continue;
        }
        const char *name = GetClientCmdName(CL[i].client);
        LogMessage(X_INFO, "slynxcap: %s (pid %d): %u frames in %d s, %u held back to their slot\n",
                   name ? name : "?", (int) GetClientPid(CL[i].client), CL[i].seen, FRAME_LOG_MS / 1000,
                   CL[i].held);
        CL[i].seen = CL[i].held = 0;
    }
    return FRAME_LOG_MS;
}
#endif

/* SLYNXCAP: an extension with no requests, only there to be found (XQueryExtension): slynxsys
 * tells from it whether the module is loaded */
static int no_request(ClientPtr client)
{
    return BadRequest;
}

static void slynxcap_init(void)
{
    ExtensionEntry *present = CheckExtension(PRESENT_NAME);
    if (!present) {
        LogMessage(X_WARNING, "slynxcap: no Present extension; frame rates are not limited\n");
        return;
    }
    PRESENT_BASE = present->base;
    ORIG_PROC = ProcVector[PRESENT_BASE];
    ORIG_SWAPPED = SwappedProcVector[PRESENT_BASE];
    ProcVector[PRESENT_BASE] = proc_present;
    SwappedProcVector[PRESENT_BASE] = sproc_present;
    FPS_ATOM = MakeAtom("_SLYNX_FPS", strlen("_SLYNX_FPS"), TRUE);
    AddCallback(&ClientStateCallback, client_state, NULL);
#ifdef SLYNXCAP_FRAME_LOG
    LOG_TIMER = TimerSet(LOG_TIMER, 0, FRAME_LOG_MS, log_tick, NULL);
#endif
    AddExtension("SLYNXCAP", 0, 0, no_request, no_request, NULL, StandardMinorOpcode);
    LogMessage(X_INFO, "slynxcap: ready; windows with _SLYNX_FPS show at most that many frames a second\n");
}

/* ---- the module ---- */
static void *slynxcap_setup(void *module, void *opts, int *errmaj, int *errmin)
{
    (void) opts; (void) errmaj; (void) errmin;
    static const ExtensionModule EXT[] = { { slynxcap_init, "slynxcap", NULL } };
    /* a server of another ABI: Xorg's loader refuses us itself (ABI_EXTENSION_VERSION in VERS) */
    LoadExtensionList(EXT, 1, FALSE);
    return module;
}

static XF86ModuleVersionInfo VERS = {
    "slynxcap", "slynx", MODINFOSTRING1, MODINFOSTRING2, XORG_VERSION_CURRENT, 0, 1, 0,
    ABI_CLASS_EXTENSION, ABI_EXTENSION_VERSION, MOD_CLASS_EXTENSION, { 0, 0, 0, 0 }
};

_X_EXPORT XF86ModuleData slynxcapModuleData = { &VERS, slynxcap_setup, NULL };
