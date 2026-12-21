/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → Check: this machine's AI servers (what each is built for, its version, the last check) and below them
 * every model of this machine, each with its last check (aicheck.c). Check servers / Check models run
 * "slynxsys --ai check [--models]" on its own; the page reads its results file every second meanwhile, so
 * leaving the page or closing slynxsys doesn't stop it (Stop does). */
#include "../sys.h"
#include "../aicheck.h"
#include "../aiservers.h"
#include "../llama.h"
#include "../tools.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NS 5
#define NM 160

static const struct {
    const char *id, *name, *tested;
} S[NS] = {
    { AICHECK_LLAMA, "llama.cpp", TESTED_LLAMA },
    { AICHECK_SD, "stable-diffusion.cpp", TESTED_SD },
    { AICHECK_WHISPER, "whisper.cpp", TESTED_WHISPER },
    { AICHECK_VOICE, "Voice (S2 Pro)", TESTED_LLAMA },
    { AICHECK_SEARCH, "SearXNG", NULL },
};

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *list, *mlist, *servers, *models, *stop;
    char text[NS][1400];
    const char *rows[NS];
    char picture[NS][1200];
    int nm, mkind[NM];
    char mid[NM][128], mname[NM][200], mtext[NM][800], mpicture[NM][1200];
    const char *mrows[NM];
    int timer;
} P;

static void program_of(int i, char *out, size_t n)
{
    *out = 0;
    if (i == 0)
        llama_server_path(out, n);
    else if (i == 1)
        pictures_server_path(out, n);
    else if (i == 2)
        listen_server_path(out, n);
    else if (i == 3)
        voice_server_path(out, n);
}

/* the version without the name the row has already ("6e8dc5d, as tested"), what it's built for; 2 red */
static int version_of(int i, char *out, size_t n, char *built, size_t bn)
{
    char prog[1024], line[700];
    *out = *built = 0;
    if (!S[i].tested)
        return 0;
    program_of(i, prog, sizeof prog);
    int r = ai_server_parts(prog, S[i].name, S[i].tested, i == 1, line, sizeof line, built, bn);
    size_t k = strlen(S[i].name);
    snprintf(out, n, "%s", !strncmp(line, S[i].name, k) && line[k] == ' ' ? line + k + 1 : line);
    return r;
}

/* a check's result in words: checking …, not checked, ✔ 41 s, ✘ why; 1 it went wrong */
static int result_of(const AiCheck *c, int now, char *out, size_t n)
{
    if (now)
        snprintf(out, n, "%s", _("checking …"));
    else if (!c)
        snprintf(out, n, "%s", _("not checked"));
    else if (c->result == AICHECK_OK)
        snprintf(out, n, _("✔ %d s"), c->secs);
    else if (c->result == AICHECK_PARTLY)
        snprintf(out, n, "! %d s · %.300s", c->secs, c->why);
    else
        snprintf(out, n, _("✘ %s"), c->why);
    return !now && c && c->result != AICHECK_OK;
}

static void fill(SxApp *app, void *d);

static void fill_later(void)
{
    if (!P.timer)
        P.timer = sx_after(form_window(P.form)->app, 1000, fill, NULL);
}

static void row_icons(SxWidget *list, int row, int picture)
{
    const char *icons[2] = { "media-playback-start", "image-x-generic" };
    const char *tips[2] = { _("Check this one"), _("Show the picture") };
    sx_list_row_actions(list, row, icons, tips, picture ? 2 : 1);
}

static void fill(SxApp *app, void *d)
{
    (void) app; (void) d;
    P.timer = 0;
    if (!sys_form_is(P.form, P.token))
        return;
    static AiCheck all[200];
    char running[200];
    int pid, n = aicheck_results(all, 200, running, sizeof running, &pid);
    const XRenderColor *danger = &form_window(P.form)->app->theme.danger.color;
    int red[NS];
    for (int i = 0; i < NS; i++) {             /* the servers */
        char version[700], built[40], result[400];
        int v = version_of(i, version, sizeof version, built, sizeof built);
        const AiCheck *c = aicheck_find(all, n, S[i].id);
        red[i] = result_of(c, pid && !strcmp(running, S[i].id), result, sizeof result) || v == 2;
        snprintf(P.picture[i], sizeof P.picture[i], "%s", c ? c->picture : "");
        snprintf(P.text[i], sizeof P.text[i], "%s\t%s\t%.600s\t%.200s\t%.400s", S[i].name, built, version,
                 c ? c->what : "", result);
        P.rows[i] = P.text[i];
    }
    sx_list_set_items(P.list, P.rows, NS, -1);
    for (int i = 0; i < NS; i++) {
        row_icons(P.list, i, *P.picture[i]);
        sx_list_row_tint(P.list, i, red[i] ? danger : NULL, red[i]);
    }
    P.nm = aicheck_models(P.mid, P.mname, P.mkind, NM);  /* the models */
    static const char *const KIND[] = { [0] = N_("Chat"), [TOOL_KIND_PICTURES] = N_("Pictures"),
                                        [TOOL_KIND_VOICE] = N_("Voice"), [TOOL_KIND_LISTEN] = N_("Listen") };
    static int mred[NM];
    for (int i = 0; i < P.nm; i++) {
        char result[400];
        const AiCheck *c = aicheck_find(all, n, P.mid[i]);
        mred[i] = result_of(c, pid && !strcmp(running, P.mid[i]), result, sizeof result);
        snprintf(P.mpicture[i], sizeof P.mpicture[i], "%s", c ? c->picture : "");
        const char *kind = P.mkind[i] >= 0 && P.mkind[i] <= TOOL_KIND_LISTEN && KIND[P.mkind[i]] ? _(KIND[P.mkind[i]]) : "";
        snprintf(P.mtext[i], sizeof P.mtext[i], "%s\t%.199s\t%.400s", kind, P.mname[i], result);
        P.mrows[i] = P.mtext[i];
    }
    sx_list_set_items(P.mlist, P.mrows, P.nm, -1);
    for (int i = 0; i < P.nm; i++) {
        row_icons(P.mlist, i, *P.mpicture[i]);
        sx_list_row_tint(P.mlist, i, mred[i] ? danger : NULL, mred[i]);
    }
    sx_widget_show(P.stop, pid != 0);
    sx_widget_disable(P.servers, pid != 0);
    sx_widget_disable(P.models, pid != 0);
    sx_window_relayout(form_window(P.form));
    if (pid)
        fill_later();                   /* while it runs: every second */
}

static int busy(void)
{
    static AiCheck all[200];
    char running[200];
    int pid;
    aicheck_results(all, 200, running, sizeof running, &pid);
    if (pid)
        sys_status(_("A check runs already."));
    return pid != 0;
}

static void run(const char *what)       /* "--models", an id, NULL: the servers */
{
    char *argv[] = { "slynxsys", "--ai", "check", (char *) what, NULL };
    sys_spawn(argv);
    fill_later();
}

static void act(const char *id, const char *picture, int act)
{
    if (act == 1 && *picture) {
        char *argv[] = { "slynxview", (char *) picture, NULL };
        sys_spawn(argv);
    } else if (!busy())
        run(id);
}

static void on_server(SxWidget *w, int row, int a, void *d)
{
    (void) w; (void) d;
    if (row >= 0 && row < NS)
        act(S[row].id, P.picture[row], a);
}

static void on_model(SxWidget *w, int row, int a, void *d)
{
    (void) w; (void) d;
    if (row >= 0 && row < P.nm)
        act(P.mid[row], P.mpicture[row], a);
}

static void on_servers(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!busy())
        run(NULL);
}

static void on_models(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!busy())
        run("--models");
}

static void on_stop(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char running[200];
    int pid;
    static AiCheck all[200];
    aicheck_results(all, 200, running, sizeof running, &pid);
    if (pid > 0)
        kill(pid, SIGTERM);             /* the servers it started stay: they stop when unused */
    fill_later();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    P.form = f;
    P.token = form_token(f);
    P.timer = 0;
    form_full_width(f);
    form_text(f, N_("A small job for each server: models are loaded for it."));
    P.servers = sx_button_new(win, _("Check servers"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.servers, on_servers, NULL);
    P.models = sx_button_new(win, _("Check models"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.models, on_models, NULL);
    P.stop = sx_button_new(win, _("Stop"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.stop, on_stop, NULL);
    SxWidget *line[3] = { P.servers, P.models, P.stop };
    form_line_left(f, line, 3);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(P.list, on_server, NULL);
    form_wide(f, P.list);               /* five rows: as tall as they are, the models get the rest */
    form_heading(f, N_("Models"));
    P.mlist = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(P.mlist, on_model, NULL);
    form_fill(f, P.mlist, 160, 10);
    fill(win->app, NULL);
}

const SysPage page_aicheck = {
    .area = N_("AI"), .name = N_("Check"), .id = "ai/check",
    .words = "check test ai servers models working llama whisper stable diffusion voice search versions vulkan cuda cpu",
    .about = "Whether this machine's AI servers & models work.",
    .build = build,
};
