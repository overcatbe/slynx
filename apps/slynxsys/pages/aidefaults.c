/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → Defaults: which model and which helper of each kind AIcoveSX uses, and when what nobody uses
 * stops. All of it in ~/.config/slynx/ai:
 *
 *   chat-model        the model when a persona names none of its own: "" Auto (the one that runs,
 *                     else the first), a model's id, "host/id" another machine's
 *   pictures-server   "" Auto (the one that runs, else the first), a tool's id, "@host" that
 *   voice-server      machine's; a persona's own (its pictures-server: and voice-server:) wins
 *   listen-server
 *   search-server
 *   idle-stop         minutes (5, 10, 30, 60) or never: for the model and every AI helper
 *   fit               models on this machine: auto (together when they fit, by memory), together,
 *                     turns (one at a time); none: recommended for the machine (gpufit.c)
 *
 * Every row is a dropdown, also with one thing in it. A choice that isn't here now (a machine that
 * didn't answer, a tool gone) stays in the list, marked, so Apply doesn't lose it. */
#define _GNU_SOURCE
#include "../sys.h"
#include "../llama.h"
#include "../remote.h"
#include "../tools.h"
#include "../gpufit.h"
#include <stdio.h>
#include <string.h>

#define MAXI (TOOL_MAX + REMOTE_MAX + 4)

typedef struct {
    char val[MAXI][200], name[MAXI][200];
    const char *v[MAXI], *n[MAXI];
    int count;
} Rows;

static Rows R[TOOL_N_KINDS];            /* [TOOL_KIND_NONE]: the chat models */

static void add(Rows *r, const char *val, const char *name)
{
    if (r->count >= MAXI)
        return;
    for (int i = 0; i < r->count; i++)
        if (!strcmp(r->val[i], val))
            return;
    snprintf(r->val[r->count], sizeof r->val[0], "%s", val);
    snprintf(r->name[r->count], sizeof r->name[0], "%s", name);
    r->v[r->count] = r->val[r->count];
    r->n[r->count] = r->name[r->count];
    r->count++;
}

/* the one set now, when it isn't among them: kept, marked */
static void keep_current(Rows *r, const char *cur)
{
    if (!cur || !*cur)
        return;
    for (int i = 0; i < r->count; i++)
        if (!strcmp(r->val[i], cur))
            return;
    char name[200];
    if (*cur == '@')
        /* TRANSLATORS: a machine chosen in Defaults that didn't answer the last time it was asked */
        snprintf(name, sizeof name, _("🖥 %.60s (not available now)"), cur + 1);
    else
        /* TRANSLATORS: a tool or model chosen in Defaults that isn't there any more */
        snprintf(name, sizeof name, _("%.100s (not here now)"), cur);
    add(r, cur, name);
}

static void fill_chat(void)
{
    Rows *r = &R[TOOL_KIND_NONE];
    r->count = 0;
    add(r, "", _("Auto"));
    static Launcher l[64];
    int nl = llama_launchers_load(l, 64);
    for (int i = 0; i < nl; i++)
        if (!*l[i].host)
            add(r, l[i].id, l[i].name);
    static RemoteItem it[REMOTE_MAX];
    int n = remote_known(it, REMOTE_MAX);
    for (int i = 0; i < n; i++) {
        if (it[i].kind != RK_MODEL || !it[i].present)
            continue;
        char val[200], name[200];
        snprintf(val, sizeof val, "%.60s/%.120s", it[i].host, it[i].id);
        snprintf(name, sizeof name, "%.120s  🖥 %.60s", it[i].name, it[i].host);
        add(r, val, name);
    }
    keep_current(r, sx_setting_get("ai", "chat-model"));
}

static void fill_kind(int kind)
{
    Rows *r = &R[kind];
    r->count = 0;
    add(r, "", _("Auto"));
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX);
    for (int i = 0; i < nt; i++)
        if (*t[i].address && tool_kind(t[i].id) == kind)
            add(r, t[i].id, t[i].title);
    char hosts[REMOTE_MAX][64];
    int nh = remote_helper_hosts(tool_kind_prefixes(kind), hosts, REMOTE_MAX);
    for (int i = 0; i < nh; i++) {
        char val[80], name[100];
        snprintf(val, sizeof val, "@%.60s", hosts[i]);
        snprintf(name, sizeof name, "🖥 %.60s", hosts[i]);
        add(r, val, name);
    }
    char cur[160];                      /* (an old "-from" too: load shows it) */
    ai_server_choice(kind, cur, sizeof cur);
    keep_current(r, cur);
}

static void build(SysForm *f)
{
    form_full_width(f);
    form_text(f, N_("What AIcoveSX uses when a persona doesn't say. Auto: the one that runs, else the first."));
    fill_chat();
    form_setting_dropdown(f, N_("Chat"), "ai", "chat-model", R[0].v, R[0].n, R[0].count, "");
    static const struct { int kind; const char *label; } K[] = {
        { TOOL_KIND_PICTURES, N_("Pictures") }, { TOOL_KIND_VOICE, N_("Voice") },
        { TOOL_KIND_LISTEN, N_("Listen") }, { TOOL_KIND_SEARCH, N_("Search") },
    };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) {
        fill_kind(K[i].kind);
        Rows *r = &R[K[i].kind];
        form_setting_dropdown(f, K[i].label, "ai", ai_server_key(K[i].kind), r->v, r->n, r->count, "");
    }
    form_gap(f);
    static const char *const IDLE[] = { "5", "10", "30", "60", "never" },
                             *const IDLE_N[] = { N_("after 5 minutes"), N_("after 10 minutes"), N_("after 30 minutes"),
                                                 N_("after an hour"), N_("never") };
    form_setting_choice(f, N_("Stop what nobody uses"), "ai", "idle-stop", IDLE, IDLE_N, 5, "10");
    form_text(f, N_("The model and every helper (pictures, voice, listening, search). A helper that's busy "
                    "(a picture that takes long) counts as used."));
    /* models on this machine: by memory (gpufit.c) */
    form_gap(f);
    static const char *const FIT[] = { "auto", "together", "turns" },
                             *const FIT_N[] = { N_("Auto: together when they fit"), N_("Always together"),
                                                N_("One at a time") };
    char why[160], line[400];
    int rec = fit_recommended(why, sizeof why);
    form_setting_choice(f, N_("Models on this machine"), "ai", "fit", FIT, FIT_N, 3, rec == FIT_AUTO ? "auto" : "turns");
    /* TRANSLATORS: the recommended choice and why: "Auto (AMD, shared memory 44 GB)" */
    snprintf(line, sizeof line, _("Recommended here: %s (%s)."), rec == FIT_AUTO ? _("Auto") : _("One at a time"), why);
    form_text(f, line);
    form_text(f, N_("The chat model, the picture server and the voice: loaded together while they fit in the GPU's "
                    "memory, else what isn't needed steps aside (the helpers first, the chat model last) and comes "
                    "back after the picture or the voice. What each takes is measured when it starts."));
    GpuMem m;
    if (gpu_mem(&m)) {
        snprintf(line, sizeof line, _("In use now: %.1f of %.1f GB."), (double) m.used / (1 << 30),
                 (double) m.total / (1 << 30));
        form_text(f, line);
    }
    static char keys[24][300];
    static long long bytes[24];
    int nk = fit_learned_list(keys, bytes, 24);
    for (int i = 0; i < nk; i++) {      /* measured: "s2-pro-Q8_0.gguf: 6.1 GB" */
        const char *k = keys[i], *slash = strrchr(k, '/');
        if (!strncmp(k, "model:", 6))
            k = slash ? slash + 1 : k + 6;
        snprintf(line, sizeof line, _("%s takes %.1f GB"), k, (double) bytes[i] / (1 << 30));
        form_text(f, line);
    }
}

static void load(SysForm *f)
{
    form_theme_load(f);
    /* set before there were Defaults (the chat's "here / machine" dropdown): shown as that machine */
    for (int k = TOOL_KIND_NONE + 1; k < TOOL_N_KINDS; k++) {
        char cur[160];
        ai_server_choice(k, cur, sizeof cur);
        if (*cur && !sx_setting_get("ai", ai_server_key(k)))
            sx_setting_put("ai", ai_server_key(k), cur);
    }
    form_theme_refresh(f);
}

const SysPage page_aidefaults = {
    .area = N_("AI"), .name = N_("Defaults"), .id = "ai/defaults",
    .words = "defaults default model server pictures voice listen whisper search idle stop auto",
    .about = "Which model and helpers AIcoveSX uses, and when what nobody uses stops.",
    .build = build, .load = load, .apply = form_theme_apply,
};
