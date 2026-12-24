/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → Check: this machine's AI servers (what each is built for, its version, the last check) and below them
 * every model of this machine, each with its last check (aicheck.c). Check servers / Check models run
 * "slynxsys --ai check [--models]" on its own; the page reads its results file every second meanwhile, so
 * leaving the page or closing slynxsys doesn't stop it (Stop all does: tools.c). */
#include "../sys.h"
#include "../aicheck.h"
#include "../aiservers.h"
#include "../llama.h"
#include "../tools.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NS 5
#define NM 160

static const struct {
    const char *id, *name;
    const AiTested *tested;
} S[NS] = {
    { AICHECK_LLAMA, "llama.cpp", &TESTED_LLAMA },
    { AICHECK_SD, "stable-diffusion.cpp", &TESTED_SD },
    { AICHECK_WHISPER, "whisper.cpp", &TESTED_WHISPER },
    { AICHECK_VOICE, "Voice (S2 Pro)", &TESTED_LLAMA },
    { AICHECK_SEARCH, "SearXNG", NULL },
};

/* a row's icons: the check, then what its last one left: the picture, the log, the tested versions (a server too old) */
enum { A_CHECK, A_PICTURE, A_LOG, A_UPDATE, N_ACTS };
typedef struct {
    int act[N_ACTS], n;
    char picture[1200], log[1200];
} Icons;

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *list, *mlist, *servers, *models;
    char text[NS][1400];
    const char *rows[NS];
    Icons icons[NS], micons[NM];
    int nm, mkind[NM];
    char mid[NM][128], mname[NM][200], mtext[NM][800];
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

/* the version in short ("6e8dc5d, as tested", "5df75b2 · too old"), what it's built for; 2 red */
static int version_of(int i, char *out, size_t n, char *built, size_t bn)
{
    char prog[1024], line[700];
    *out = *built = 0;
    if (!S[i].tested)
        return 0;
    program_of(i, prog, sizeof prog);
    int r = ai_server_parts(prog, S[i].tested, line, sizeof line, built, bn);
    if (!*line)
        return r;
    char commit[48] = "";
    sscanf(line + strlen(S[i].tested->name), " %47[0-9a-f]", commit);
    int old = ai_server_old(prog, S[i].tested);
    size_t k = strlen(S[i].tested->commit);
    if (!strncmp(commit, S[i].tested->commit, strlen(commit) < k ? strlen(commit) : k))
        /* TRANSLATORS: an AI server's version, the one slynx was tested with */
        snprintf(out, n, _("%s, as tested"), commit);
    else
        /* TRANSLATORS: an AI server's version against the tested one */
        snprintf(out, n, "%s · %s", commit, old == 1 ? _("too old") : old < 0 ? _("age unknown") : _("newer"));
    return r;
}

/* a check's result in words: checking …, not checked, else aicheck_line's; 1 partly, 2 it went wrong */
static int result_of(const AiCheck *c, int now, char *out, size_t n)
{
    if (!now && c)
        return aicheck_line(c, out, n);
    snprintf(out, n, "%s", now ? _("checking …") : _("not checked"));
    return 0;
}

void aicheck_tint(SxWidget *list, int row, int level)
{
    const SxTheme *t = &list->win->app->theme;
    sx_list_row_tint(list, row, !level ? NULL : level == 1 ? &t->accent.color : &t->danger.color, level > 0);
}

static void fill(SxApp *app, void *d);

static void fill_later(void)
{
    if (!P.timer)
        P.timer = sx_after(form_window(P.form)->app, 1000, fill, NULL);
}

static void row_icons(SxWidget *list, int row, Icons *r, const AiCheck *c, int old)
{
    static const char *const ICON[N_ACTS] = { "media-playback-start", "image-x-generic", "text-x-log", "help-browser" };
    const char *TIP[N_ACTS] = { _("Check this one"), _("Show the picture"), _("Show the log"), _("Tested versions") };
    const char *icons[N_ACTS], *tips[N_ACTS];
    snprintf(r->picture, sizeof r->picture, "%s", c ? c->picture : "");
    snprintf(r->log, sizeof r->log, "%s", c ? c->log : "");
    r->n = 0;
    r->act[r->n++] = A_CHECK;
    if (*r->picture)
        r->act[r->n++] = A_PICTURE;
    if (*r->log)
        r->act[r->n++] = A_LOG;
    if (old || (c && c->result == AICHECK_OLD))
        r->act[r->n++] = A_UPDATE;
    for (int i = 0; i < r->n; i++)
        icons[i] = ICON[r->act[i]], tips[i] = TIP[r->act[i]];
    sx_list_row_actions(list, row, icons, tips, r->n);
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
    int level[NS], old[NS];
    const AiCheck *sc[NS];
    for (int i = 0; i < NS; i++) {             /* the servers */
        char version[700], built[40], result[400];
        int v = version_of(i, version, sizeof version, built, sizeof built);
        const AiCheck *c = sc[i] = aicheck_find(all, n, S[i].id);
        level[i] = result_of(c, pid && !strcmp(running, S[i].id), result, sizeof result);
        char prog[1024];
        program_of(i, prog, sizeof prog);
        old[i] = S[i].tested && ai_server_old(prog, S[i].tested) == 1;
        if (v == 2)
            level[i] = 2;
        snprintf(P.text[i], sizeof P.text[i], "%s\t%s\t%.600s\t%.200s\t%.400s", S[i].name, built, version,
                 c ? c->what : "", result);
        P.rows[i] = P.text[i];
    }
    sx_list_set_items(P.list, P.rows, NS, -1);
    for (int i = 0; i < NS; i++) {
        row_icons(P.list, i, &P.icons[i], sc[i], old[i]);
        aicheck_tint(P.list, i, level[i]);
    }
    P.nm = aicheck_models(P.mid, P.mname, P.mkind, NM);  /* the models */
    static const char *const KIND[] = { [0] = N_("Chat"), [TOOL_KIND_PICTURES] = N_("Pictures"),
                                        [TOOL_KIND_VOICE] = N_("Voice"), [TOOL_KIND_LISTEN] = N_("Listen") };
    static int mlevel[NM];
    for (int i = 0; i < P.nm; i++) {
        char result[400];
        const AiCheck *c = aicheck_find(all, n, P.mid[i]);
        mlevel[i] = result_of(c, pid && !strcmp(running, P.mid[i]), result, sizeof result);
        const char *kind = P.mkind[i] >= 0 && P.mkind[i] <= TOOL_KIND_LISTEN && KIND[P.mkind[i]] ? _(KIND[P.mkind[i]]) : "";
        snprintf(P.mtext[i], sizeof P.mtext[i], "%s\t%.199s\t%.400s", kind, P.mname[i], result);
        P.mrows[i] = P.mtext[i];
    }
    sx_list_set_items(P.mlist, P.mrows, P.nm, -1);
    for (int i = 0; i < P.nm; i++) {
        row_icons(P.mlist, i, &P.micons[i], aicheck_find(all, n, P.mid[i]), 0);
        aicheck_tint(P.mlist, i, mlevel[i]);
    }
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

/* ---- the tested versions: a text to read & copy ---- */
static SysDialog *TESTED;

static void tested_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    TESTED = NULL;
}

static void tested_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void tested_handbook(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
    sys_go("doc/handbook/ai");
}

static void tested_link(SxWidget *w, const char *url, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "xdg-open", (char *) url, NULL };
    sys_spawn(argv);
}

static void tested_window(void)
{
    if (TESTED) {
        sys_dialog_raise(TESTED);
        return;
    }
    TESTED = sys_dialog_new(_("Tested versions"), "", 615, 480, tested_gone, NULL);
    if (!TESTED)
        return;
    SysForm *f = sys_dialog_form(TESTED);
    char text[4000];
    ai_tested_text(text, sizeof text);
    SxWidget *t = sx_textbox_new(form_window(f), text, 24);
    sx_textbox_readonly(t, 1);
    sx_textbox_on_link(t, tested_link, NULL);
    form_fill(f, t, 225, 7.5);
    sys_dialog_button(TESTED, _("Close"), SX_BUTTON_ACCENT, tested_close);
    sys_dialog_button(TESTED, _("Handbook"), SX_BUTTON_NORMAL, tested_handbook);
    sys_dialog_ready(TESTED);
}

static void on_tested(SxWidget *w, void *d)
{
    (void) w; (void) d;
    tested_window();
}

static void act(const char *id, const Icons *r, int k)
{
    int what = k >= 0 && k < r->n ? r->act[k] : A_CHECK;
    if (what == A_PICTURE || what == A_LOG) {
        char *argv[] = { what == A_PICTURE ? "slynxview" : "slynxedit", (char *) (what == A_PICTURE ? r->picture : r->log), NULL };
        sys_spawn(argv);
    } else if (what == A_UPDATE)
        tested_window();
    else if (!busy())
        run(id);
}

static void on_server(SxWidget *w, int row, int a, void *d)
{
    (void) w; (void) d;
    if (row >= 0 && row < NS)
        act(S[row].id, &P.icons[row], a);
}

static void on_model(SxWidget *w, int row, int a, void *d)
{
    (void) w; (void) d;
    if (row >= 0 && row < P.nm)
        act(P.mid[row], &P.micons[row], a);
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
    SxWidget *tested = sx_button_new(win, _("Tested versions"), SX_BUTTON_NORMAL);
    sx_widget_on_change(tested, on_tested, NULL);
    SxWidget *line[3] = { P.servers, P.models, tested };
    form_line_left(f, line, 3);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(P.list, on_server, NULL);
    form_wide(f, P.list);               /* five rows: as tall as they are, the models get the rest */
    form_heading(f, N_("Models"));
    P.mlist = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(P.mlist, on_model, NULL);
    form_fill(f, P.mlist, 120, 7.5);
    fill(win->app, NULL);
}

const SysPage page_aicheck = {
    .area = N_("AI"), .name = N_("Check"), .id = "ai/check",
    .words = "check test ai servers models working llama whisper stable diffusion voice search versions vulkan cuda cpu",
    .about = "Whether this machine's AI servers & models work.",
    .build = build,
};
