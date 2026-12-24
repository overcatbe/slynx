/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's voices, around its window (editor.c: Voice, Edit… and + New ▾). Voices are made and
 * tuned in slynxvoice (apps/voice): clip, words, settings, Rename…, Delete, Export… and Import…;
 * there's no window of their own here any more.
 *
 *   voices_on_change / voices_tell   who's told of a voice renamed, added or gone: the persona window
 *                    and the list (main.c); slynxvoice tells the AIcoveSX that runs through its
 *                    socket (main.c: "voice\t…", voices.c: voices_tell_aicovesx)
 *   Voice cues…      the how-to every persona with S2 Pro and Sound tags gets, for all at once */
#define _GNU_SOURCE
#include "voicewin.h"
#include "voices.h"
#include "voice.h"
#include "persona.h"
#include "../slynxsys/sys.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LISTENERS 4
static void (*CHANGED[LISTENERS])(const char *pdir, const char *was, const char *now);

void voices_on_change(void (*changed)(const char *pdir, const char *was, const char *now))
{
    for (int i = 0; i < LISTENERS; i++)
        if (!CHANGED[i] || CHANGED[i] == changed) {
            CHANGED[i] = changed;
            return;
        }
}

void voices_tell(const char *pdir, const char *was, const char *now)
{
    for (int i = 0; i < LISTENERS; i++)
        if (CHANGED[i])
            CHANGED[i](pdir, was, now);
}

/* ---- Voice cues…: what personas with an S2 Pro voice are told about it, for all at once ---- */
static struct {
    SysDialog *d;
    SxWidget *text;
    int open;
} C;

static void cues_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    C.open = 0;
}

static void cues_own(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sx_textbox_set(C.text, voice_cues_default());
}

/* saved: the file, or none when it says what slynx says (slynx's own wording follows slynx then) */
static void cues_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char p[1100], *t = strdup(sx_textbox_get(C.text));
    voice_cues_path(p, sizeof p);
    if (!t)
        return;
    sx_trim(t);
    int ok = 1;
    if (!*t || !strcmp(t, voice_cues_default())) {
        ok = unlink(p) == 0 || errno == ENOENT;
    } else {
        FILE *f = sx_mkdirs_for(p, 0755) == 0 ? fopen(p, "w") : NULL;
        ok = f && fprintf(f, "%s\n", t) >= 0;
        if (f && fclose(f) != 0)
            ok = 0;
    }
    free(t);
    if (!ok) {
        sys_dialog_status(C.d, _("Couldn't write it."));
        return;
    }
    sys_dialog_close(C.d);
}

void voice_cues_window(SxApp *app)
{
    (void) app;
    if (C.open) {
        sys_dialog_raise(C.d);
        return;
    }
    C.d = sys_dialog_new(N_("Voice cues"), NULL, 465, 315, cues_gone, NULL);
    if (!C.d)
        return;
    C.open = 1;
    SysForm *f = sys_dialog_form(C.d);
    form_full_width(f);
    form_text(f, N_("What personas are told about their voice when it's Fish Audio S2 Pro and their Sound tags "
                    "are on: for all of them at once."));
    char *t = voice_cues();
    C.text = sx_textbox_new(form_window(f), t ? t : "", 10);
    free(t);
    sx_textbox_wrap(C.text, 1);
    form_tall(f, C.text, 180);
    sys_dialog_button(C.d, N_("slynx's own"), SX_BUTTON_NORMAL, cues_own);
    sys_dialog_button(C.d, N_("Save"), SX_BUTTON_ACCENT, cues_save);
    sys_dialog_ready(C.d);
    sys_dialog_asks(C.d, NULL);
}
