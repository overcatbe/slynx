/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → AIchatSX: settings for the multi-agent and persona room (~/.config/slynx/aichat). */
#include "../sys.h"
#include "../remote.h"
#include "../llama.h"
#include <stdio.h>
#include <string.h>

static void open_aichat(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *argv[] = { "aichatsx", NULL };
    sys_spawn(argv);
}

/* the models of this machine by their names; the default first. One chosen that isn't here any more stays in the list */
static char ID[66][160], NAME[66][200];
static const char *V[66], *N[66];
static int models(void)
{
    static Launcher l[64];
    int n = 0, nl = llama_launchers_load(l, 64), there = 0;
    const char *now = sx_setting_get("aichat", "model");
    *ID[0] = 0;
    snprintf(NAME[n++], sizeof NAME[0], "%s", _("Default"));
    for (int i = 0; i < nl; i++) {
        if (*l[i].host)
            continue;
        there |= now && !strcmp(now, l[i].id);
        snprintf(ID[n], sizeof ID[0], "%.95s", l[i].id);
        snprintf(NAME[n++], sizeof NAME[0], "%.127s", *l[i].name ? l[i].name : l[i].id);
    }
    if (now && *now && !there) {
        snprintf(ID[n], sizeof ID[0], "%s", now);
        snprintf(NAME[n++], sizeof NAME[0], _("%.100s (not here now)"), now);
    }
    for (int i = 0; i < n; i++)
        V[i] = ID[i], N[i] = NAME[i];
    return n;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    form_heading(f, N_("Room"));
    form_setting_text(f, N_("Display name"), "aichat", "name", N_("empty: your login name"), "");
    form_setting_number(f, N_("Auto-pause after"), "aichat", "pause-after", 5, 500, N_("lines"), 50);
    form_text(f, N_("Pauses agent delivery after this many lines without your input."));
    form_setting_check(f, N_("Wake only when called"), "aichat", "wake-on-call", 0);
    form_text(f, N_("Agents get new lines only when you write or a line has their @name. The lines in between come along then."));
    form_setting_check(f, N_("Link other machines"), "aichat", "link", 1);
    form_text(f, N_("Connects AIchatSX windows on machines listed under AI → Machines over SSH."));

    form_heading(f, N_("Personas"));
    form_setting_text(f, N_("Excluded personas"), "aichat", "excluded-personas", N_("folder names, comma-separated"), "");
    form_setting_dropdown(f, N_("Model to start"), "aichat", "model", V, N, models(), "");
    form_text(f, N_("Started automatically when @name calls a persona and no chat model runs."));

    SxWidget *btn = sx_button_new(win, _("Open AIchatSX"), SX_BUTTON_ACCENT);
    sx_widget_on_change(btn, open_aichat, NULL);
    form_line_left(f, &btn, 1);
}

const SysPage page_aichat = {
    .area = N_("AI"), .name = N_("AIchatSX"), .id = "ai/aichat",
    .words = "aichat aichatsx room agents personas pause link machines order",
    .about = N_("Shared chat for CLI agents & AIcoveSX personas."),
    .build = build, .load = form_theme_load, .apply = form_theme_apply,
};
