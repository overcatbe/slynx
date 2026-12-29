/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → Pictures, Voice, Search: the servers the AIs use, one page each, built the same way:
 *
 *   your tools of that kind (~/.config/slynx/tools: pictures*, voice*, searxng*): running or
 *   not, Start / Stop (../tools.c: the same as the Tools page), Open
 *   what else runs on the ports such servers use (ComfyUI 8188, AUTOMATIC1111 / Forge 7860, Fooocus
 *   7865; SearXNG 8888; …), found in the kernel's socket tables (../ports.c), with Open
 *   The LoRAs (faces) are each persona's own, in AIcoveSX's persona folders: the tools get those as
 *   $SLYNX_LORAS (~/AIcoveSX/personas; a LoRA there is "<persona>/loras/<file>")
 *   Voice also gets Fish Audio S2 Pro: its two GGUF files from ggml-org into the models folder (after
 *   the tick that its licence was read: personal use only; slynx never ships it), then a tool of yours,
 *   S2 Pro: built by itself when its files are there (aiservers.c: llama-server on 127.0.0.1:7874),
 *   which AIcoveSX speaks through (/tts); Download puts them into the voice models folder
 *
 * Nothing at all: "such empty" and what the page is for. */
#define _GNU_SOURCE
#include "../sys.h"
#include "../ports.h"
#include "../tools.h"
#include "../remote.h"
#include "../llama.h"
#include "../aicheck.h"
#include "../aiservers.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXR 24
enum { G_NONE = 1, G_LIST, G_PICKED, G_S2_GET, G_S2_BUSY };

typedef struct {
    const char *prefixes[4];        /* tool ids starting with these */
    struct { int port; const char *name; } known[6];    /* other servers, by their usual port */
    int loras;                      /* count the LoRA folder */
    const char *empty;              /* what the page is for */
} Kind;

static const Kind PICTURES = {
    { "pictures", "image", "sd-", NULL },
    { { 8188, "ComfyUI" }, { 7860, N_("AUTOMATIC1111 / Forge, or sd-server") }, { 7865, "Fooocus" }, { 0, NULL } },
    1,
    N_("The image servers the AIs paint with: stable-diffusion.cpp's sd-server with Z-Image, Qwen-Image or FLUX.2, "
       "found by itself with its models (or set below), one of your tools, ComfyUI, AUTOMATIC1111 or Forge. "
       "Running ones are found by themselves; yours are started and stopped here."),
};
static const Kind VOICE = {
    { "voice", "tts", "speech", NULL },
    { { 5002, "Coqui TTS" }, { 8880, "Kokoro" }, { 0, NULL } },
    0,
    N_("What reads answers aloud (text to speech): Fish Audio S2 Pro, found by itself once it's downloaded "
       "(below), a voice server among your tools, or another one running here."),
};
static const Kind SEARCH = {
    { "searxng", "search", NULL, NULL },
    { { 8888, "SearXNG" }, { 0, NULL } },
    0,
    N_("The web search the AIs use: a SearXNG of your own, on this machine only, found by itself (or set "
       "below) or one of your tools: started and stopped here."),
};

static const Kind LISTEN = {
    { "whisper", "listen", "stt", NULL },
    { { 7880, "whisper-server" }, { 0, NULL } },
    0,
    N_("What turns your speech into text (speech to text): whisper.cpp's whisper-server, found by itself with "
       "its models (or set below), or one of your tools. In AIcoveSX, hold the microphone beside Send and talk; "
       "the words land in the message field."),
};

typedef struct {
    int remote;                     /* index into R (another machine's), or -1 */
    int tool;                       /* index into T, or -1: something found on a port */
    int port;
    const char *name;
} Item;

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    const Kind *k;
    Tool *t;
    int nt;
    Item it[MAXR];
    int n, picked;
    RemoteItem r[REMOTE_MAX];       /* the other machines' of this kind (Settings → Machines) */
    int nr;
    char text[MAXR][500];
    const char *rows[MAXR];
    int act[MAXR][3];           /* what each row's icons do (K_*) */
    int failed[MAXR];           /* its model's last check: aicheck_line's (2 the row in red) */
    int check_timer;            /* a check runs: the rows anew every second */
    SxWidget *head, *list, *title, *desc;
    SxWidget *s2_tick, *s2_get, *s2_busy;   /* Voice: S2 Pro */
    SxWidget *lang_note;            /* Listen: "… only listens to English" */
    SxWidget *json_note;            /* Search: json isn't switched on in its settings.yml */
} P;

/* a row's icons: a tool's ▶ or ■ and its folder (the model's, for the ones slynxsys builds) */
enum { K_START, K_STOP, K_OPEN, K_CHECK };
static const char *const K_ICON[] = { "media-playback-start", "media-playback-stop", "folder-open", "system-run" };
static const char *const K_TIP[] = { N_("Start"), N_("Stop"), N_("Open folder"), N_("Check this model") };


static void row_icons(int row, const int *kinds, int n)
{
    const char *icons[3], *tips[3];
    for (int k = 0; k < n; k++) {
        P.act[row][k] = kinds[k];
        icons[k] = K_ICON[kinds[k]];
        tips[k] = _(K_TIP[kinds[k]]);
    }
    sx_list_row_actions(P.list, row, icons, tips, n);
}

static int mine(const Tool *t)
{
    for (int i = 0; i < 4 && P.k->prefixes[i]; i++)
        if (!strncmp(t->id, P.k->prefixes[i], strlen(P.k->prefixes[i])))
            return 1;
    return 0;
}

static void s2_fill(void);
static void check_tick(SxApp *app, void *d);

static void fill(void)
{
    if (!sys_form_is(P.form, P.token))
        return;
    P.nt = tools_load(P.t, TOOL_MAX);   /* anew: a model added, a folder changed (the built ones follow) */
    if (P.s2_get)
        s2_fill();
    P.n = 0;
    int running = 0;
    static AiCheck checks[200];     /* the model checks' last results (aicheck.c) */
    char checking[200];
    int check_pid, nc = aicheck_results(checks, 200, checking, sizeof checking, &check_pid);
    for (int i = 0; i < P.nt && P.n < MAXR; i++)
        if (mine(&P.t[i])) {
            Item *x = &P.it[P.n];
            x->remote = -1;
            x->tool = i;
            int st = tool_state(&P.t[i]);
            running += st == TOOL_RUNNING;
            const AiCheck *c = aicheck_find(checks, nc, P.t[i].id);
            char last[400];
            P.failed[P.n] = 0;
            if (check_pid && !strcmp(checking, P.t[i].id))
                snprintf(last, sizeof last, "%s", _("checking …"));
            else if (c && c->result != AICHECK_OK)          /* its last check: why it doesn't do */
                P.failed[P.n] = aicheck_line(c, last, sizeof last);
            else
                snprintf(last, sizeof last, "%.120s", P.t[i].desc);
            snprintf(P.text[P.n], sizeof P.text[0], "%s %.100s\t%s\t%.60s\t%.160s", st == TOOL_RUNNING ? "●" : " ",
                     P.t[i].title, st == TOOL_RUNNING ? _("running") : st == TOOL_STARTING ? _("starting …") : _("stopped"),
                     P.t[i].address, last);
            P.rows[P.n] = P.text[P.n];
            P.n++;
        }
    /* other servers on their usual ports, unless one of the tools runs there */
    static Port ports[512];
    int np = ports_read(ports, 512);
    for (int k = 0; k < 6 && P.k->known[k].port && P.n < MAXR; k++) {
        int port = P.k->known[k].port, listens = 0, ours = 0;
        for (int i = 0; i < np; i++)
            listens |= ports[i].tcp && ports[i].port == port;
        char want[16];
        snprintf(want, sizeof want, ":%d", port);
        for (int i = 0; i < P.n; i++)
            if (P.it[i].tool >= 0 && strstr(P.t[P.it[i].tool].address, want) &&
                tool_state(&P.t[P.it[i].tool]) == TOOL_RUNNING)
                ours = 1;
        if (!listens || ours || remote_tunnel(port, NULL, 0, NULL, 0))   /* a tunnel: listed as that machine's */
            continue;
        Item *x = &P.it[P.n];
        x->remote = -1;
        x->tool = -1;
        x->port = port;
        x->name = P.k->known[k].name;
        running++;
        /* TRANSLATORS: a list row; the tabs separate its columns, keep them */
        snprintf(P.text[P.n], sizeof P.text[0], _("● %s\trunning\thttp://127.0.0.1:%d\tstarted by another program"),
                 _(x->name), port);
        P.rows[P.n] = P.text[P.n];
        P.n++;
    }
    /* the other machines': started there, used here through a tunnel */
    static RemoteItem all[REMOTE_MAX];
    int na = remote_known(all, REMOTE_MAX);
    P.nr = 0;
    for (int i = 0; i < na && P.n < MAXR; i++) {
        int is = 0;
        for (int k = 0; k < 4 && P.k->prefixes[k] && !is; k++)
            is = !strncmp(all[i].id, P.k->prefixes[k], strlen(P.k->prefixes[k]));
        if (!is || all[i].kind == RK_MODEL || !all[i].present)
            continue;
        RemoteItem *r = &P.r[P.nr];
        *r = all[i];
        Item *x = &P.it[P.n];
        x->remote = P.nr++;
        x->tool = -1;
        x->port = remote_local_port(r);
        int runs = remote_runs(r), up = remote_available(r->host);
        running += runs;
        /* TRANSLATORS: a list row; the tabs separate its columns, keep them */
        char row[sizeof P.text[0]];     /* r lives in P too: written apart, then copied (no overlap) */
        snprintf(row, sizeof row, "%s %.100s\t%s\t🖥 %s\t%s", runs ? "●" : " ", r->name,
                 runs ? _("running there") : _("stopped"), r->host,
                 up ? _("on another machine, used here through ssh") : _("that machine doesn't answer"));
        memcpy(P.text[P.n], row, sizeof row);
        P.rows[P.n] = P.text[P.n];
        P.n++;
    }
    form_show_group(P.form, G_NONE, P.n == 0);
    form_show_group(P.form, G_LIST, P.n > 0);
    if (P.json_note) {                  /* Search: AIcoveSX asks SearXNG for json */
        char yml[1024];
        search_settings(yml, sizeof yml);
        sx_label_set(P.json_note, *yml && search_json_on(yml) == 0
                                      ? _("json isn't switched on in its settings.yml: AIcoveSX can't search with it.")
                                      : "");
    }
    if (P.lang_note) {                  /* Listen: an English-only model, picked or running */
        const Tool *en = NULL;
        for (int i = 0; i < P.n && !en; i++) {
            const Item *x = &P.it[i];
            if (x->tool >= 0 && P.t[x->tool].built && listen_english_only(P.t[x->tool].id) &&
                (i == P.picked || tool_state(&P.t[x->tool]) >= TOOL_STARTING))
                en = &P.t[x->tool];
        }
        char note[300] = "";
        if (en)
            snprintf(note, sizeof note, _("%s only listens to English."), en->title);
        sx_label_set(P.lang_note, note);
    }
    char h[200];
    snprintf(h, sizeof h, _("%d running"), running);
    sx_label_set(P.head, h);
    sx_list_set_items(P.list, P.rows, P.n, P.picked < P.n ? P.picked : -1);
    for (int i = 0; i < P.n; i++) {
        Item *x = &P.it[i];
        if (x->remote >= 0) {
            RemoteItem *r = &P.r[x->remote];
            int k[1] = { remote_runs(r) ? K_STOP : K_START };
            if (remote_available(r->host))
                row_icons(i, k, 1);
        } else if (x->tool >= 0) {
            const Tool *t = &P.t[x->tool];
            int st = tool_state(t), k[3], nk = 0;
            k[nk++] = st == TOOL_RUNNING || st == TOOL_STARTING ? K_STOP : K_START;
            if (t->built && !*t->remote && tool_kind(t->id) != TOOL_KIND_SEARCH)
                k[nk++] = K_CHECK;      /* a model slynxsys runs here */
            k[nk++] = K_OPEN;
            row_icons(i, k, nk);
        }                           /* another program's server: its folder isn't known */
        aicheck_tint(P.list, i, x->tool >= 0 ? P.failed[i] : 0);
    }
    sx_window_relayout(form_window(P.form));
    if (check_pid && !P.check_timer)
        P.check_timer = sx_after(form_window(P.form)->app, 1000, check_tick, NULL);
}

static void check_tick(SxApp *app, void *d)
{
    (void) app; (void) d;
    P.check_timer = 0;
    fill();                         /* (again in a second while the check runs) */
}

static void on_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) d;
    if (row < 0 || row >= P.n || act < 0 || act > 2)
        return;
    P.picked = row;
    Item *x = &P.it[row];
    int kind = P.act[row][act];
    char msg[400] = "";
    if (x->remote >= 0) {
        RemoteItem *r = &P.r[x->remote];
        if (kind == K_START) {
            sys_status(_("Starting it there …"));
            remote_start(r, msg, sizeof msg);
        } else if (kind == K_STOP) {
            remote_stop_port(remote_local_port(r), msg, sizeof msg);
        }
    } else if (x->tool >= 0) {
        Tool *t = &P.t[x->tool];
        if (kind == K_CHECK) {          /* on its own (aicheck.c): the row says how it went */
            static AiCheck all[200];
            char running[200];
            int pid;
            aicheck_results(all, 200, running, sizeof running, &pid);
            if (pid)
                snprintf(msg, sizeof msg, "%s", _("A check runs already."));
            else {
                char *argv[] = { "slynxsys", "--ai", "check", t->id, NULL };
                sys_spawn(argv);
            }
        } else if (kind == K_START)
            tool_start(P.t, P.nt, t, msg, sizeof msg);
        else if (kind == K_STOP)
            tool_stop(t, msg, sizeof msg);
        else
            sys_open_folder(t->folder);
    }
    if (*msg)
        sys_status(msg);
    fill();
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    P.picked = sx_list_get(w);
    fill();
}

static void tick(SysForm *f)
{
    fill();
    form_after(f, 3000, tick);
}

static void load(SysForm *f)
{
    fill();
    form_after(f, 3000, tick);
}

static void build_kind(SysForm *f, const Kind *k)
{
    SxWindow *win = form_window(f);
    free(P.t);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.k = k;
    P.picked = -1;
    P.t = calloc(TOOL_MAX, sizeof *P.t);
    P.nt = tools_load(P.t, TOOL_MAX);
    form_full_width(f);
    machines_line(f);
    form_group(f, G_NONE);
    form_heading(f, N_("such empty"));
    form_text(f, k->empty);
    form_group(f, G_LIST);
    P.head = sx_label_new(win, "", SX_LABEL_HEADING);
    form_wide(f, P.head);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 120, 15);      /* what each one is: its last column */
    form_group(f, 0);
}

/* slynxart: pictures without a chat, looks for the personas (apps/art) */
static void open_slynxart(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!sx_in_path("slynxart")) {
        sys_status(_("slynxart isn't installed."));
        return;
    }
    char *argv[] = { "slynxart", NULL };
    sys_spawn(argv);
}

/* ---- an AI server's line: its version against the tested one, CUDA, Vulkan or the processor only ---- */
void form_ai_server(SysForm *f, const char *program, const AiTested *tested)
{
    char t[700];
    int r = ai_server_line(program, tested, t, sizeof t);
    if (!r)
        return;
    SxWidget *l = sx_para_new(form_window(f), t, SX_LABEL_SMALL);
    if (r == 2)
        sx_para_color(l, &form_window(f)->app->theme.danger);
    form_wide(f, l);
}

static void build_pictures(SysForm *f)
{
    build_kind(f, &PICTURES);
    form_gap(f);
    /* where sd-server and the picture models are (what was found shows in the empty field) */
    static char found_server[1200], found_dir[1200];
    char fp[1024];
    if (pictures_found_server(fp, sizeof fp))
        snprintf(found_server, sizeof found_server, _("empty: %s (found)"), fp);
    else
        snprintf(found_server, sizeof found_server, "%s", _("not found: build stable-diffusion.cpp, or choose it"));
    if (pictures_found_models_dir(fp, sizeof fp))
        snprintf(found_dir, sizeof found_dir, _("empty: %s (found)"), fp);
    else
        snprintf(found_dir, sizeof found_dir, "%s", _("~/models/images; drives' images folders are found too"));
    form_setting_path(f, N_("sd-server"), "ai", "sd-server", found_server, "", 1);
    char prog[1024];
    pictures_server_path(prog, sizeof prog);
    form_ai_server(f, prog, &TESTED_SD);
    form_setting_path(f, N_("Image models folder"), "ai", "image-models", found_dir, "", 0);
    form_text(f, N_("The LoRAs (faces) are each persona's own: AIcoveSX → a persona → Pictures."));
    form_gap(f);
    form_heading(f, "slynxart");
    SxWidget *art = sx_button_new(form_window(f), _("Open slynxart"), SX_BUTTON_NORMAL);
    sx_widget_on_change(art, open_slynxart, NULL);
    form_line_left(f, &art, 1);
}

static void load_pictures(SysForm *f)
{
    form_theme_load(f);             /* the fields */
    load(f);
}

/* ---- Voice: Fish Audio S2 Pro through llama-server ---- */
#define S2_REPO "ggml-org/s2-pro-GGUF"
#define S2_LICENCE "https://huggingface.co/fishaudio/s2-pro/blob/main/LICENSE.md"
#define S2_REV "9328989ae2daa49da5ae2da76d63c75a06f26c25"      /* the version these sizes and sums are of */
static const struct { const char *file; long long size; const char *sum; } S2[2] = {
    { "s2-pro-Q8_0.gguf", 4290962464LL, "b7dc9183a192b2a0314d938fa7ead37ed8527fd55800d213681a8fdd07be21d6" },
    { "mmproj-s2-pro-BF16.gguf", 2045798720LL, "ecb53fd8d0ca3df51b92983bbb5b69da2589a1e30dceb3da02dd5c04f16ab883" },
};

static void s2_path(int i, char *out, size_t n)
{
    char dir[1024];
    voice_models_dir(dir, sizeof dir);
    snprintf(out, n, "%.1000s/%s", dir, S2[i].file);
}

static int s2_have(void)
{
    for (int i = 0; i < 2; i++) {
        char p[1100];
        s2_path(i, p, sizeof p);
        if (access(p, R_OK) != 0)
            return 0;
    }
    return 1;
}

/* a built S2 Pro is in the list (aiservers.c: its files and llama-server are there) */
static int s2_built(void)
{
    for (int i = 0; i < P.nt; i++)
        if (P.t[i].built && tool_kind(P.t[i].id) == TOOL_KIND_VOICE)
            return 1;
    return 0;
}

static void s2_fill(void)
{
    char d0[1100], d1[1100];            /* either: with one of them here only the other is loaded */
    s2_path(0, d0, sizeof d0);
    s2_path(1, d1, sizeof d1);
    LlamaDownload dl;
    int busy = llama_download_of(d0, &dl) || llama_download_of(d1, &dl), ready = !busy && (s2_have() || s2_built()), told = 0;
    if (ready && !s2_built()) {         /* the files, but nothing to run them with */
        sx_label_set(P.s2_busy, _("Downloaded. llama-server isn't found: set it below, or under AI → Chat."));
        told = 1;
    } else if (busy) {
        char t[200];
        if (dl.state == LLAMA_DL_RUNNING)
            snprintf(t, sizeof t, _("Downloading: %.1f of %.1f GB   (%lld%%)"), dl.have / 1073741824.0,
                     dl.total / 1073741824.0, dl.total ? dl.have * 100 / dl.total : 0);
        else
            snprintf(t, sizeof t, _("The download waits at %.1f of %.1f GB: resume it in AI → Chat."),
                     dl.have / 1073741824.0, dl.total / 1073741824.0);
        sx_label_set(P.s2_busy, t);
    }
    form_show_group(P.form, G_S2_GET, !busy && !ready);
    form_show_group(P.form, G_S2_BUSY, busy || told);
    sx_widget_disable(P.s2_get, !sx_check_get(P.s2_tick));
}

static void s2_ticked(SxWidget *w, void *d)
{
    (void) w; (void) d;
    sx_widget_disable(P.s2_get, !sx_check_get(P.s2_tick));
}

static void s2_licence(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char *argv[] = { "xdg-open", S2_LICENCE, NULL };
    sys_spawn(argv);
}

/* slynxvoice: the voices tried and tuned there (apps/voice) */
static void open_slynxvoice(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!sx_in_path("slynxvoice")) {
        sys_status(_("slynxvoice isn't installed."));
        return;
    }
    char *argv[] = { "slynxvoice", NULL };
    sys_spawn(argv);
}

static void s2_download(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!sx_check_get(P.s2_tick))
        return;
    char dir[1024];
    voice_models_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    static char url[2][300], dest[2][1100];
    const char *urls[2], *dests[2], *sums[2];
    long long sizes[2], total = 0;
    int n = 0;
    for (int i = 0; i < 2; i++) {
        char p[1100];
        s2_path(i, p, sizeof p);
        if (access(p, R_OK) == 0)       /* there already: only what's missing */
            continue;
        snprintf(url[n], sizeof url[n], "https://huggingface.co/%s/resolve/" S2_REV "/%s", S2_REPO, S2[i].file);
        snprintf(dest[n], sizeof dest[n], "%s", p);
        urls[n] = url[n];
        dests[n] = dest[n];
        sizes[n] = S2[i].size;
        sums[n] = S2[i].sum;
        total += S2[i].size;
        n++;
    }
    char m[300];
    if (!n || !llama_download(S2_REPO, urls, dests, sizes, sums, n, m, sizeof m)) {
        if (n)
            sys_status(m);
        fill();
        return;
    }
    snprintf(m, sizeof m, ngettext("Downloading %d file, %.1f GB, into %.150s. It goes on when this window closes.",
                                   "Downloading %d files, %.1f GB, into %.150s. It goes on when this window closes.",
                                   (unsigned long) n), n, total / 1073741824.0, dir);
    sys_status(m);
    fill();
}

static void build_voice(SysForm *f)
{
    build_kind(f, &VOICE);
    SxWindow *win = form_window(f);
    form_gap(f);
    form_group(f, G_S2_GET);
    form_heading(f, "Fish Audio S2 Pro");
    form_text(f, N_("Voices with moods. Personal, non-commercial use only"));
    P.s2_tick = sx_check_new(win, _("I've read Fish Audio's licence"), 0);
    sx_widget_on_change(P.s2_tick, s2_ticked, NULL);
    SxWidget *lic = sx_button_new(win, _("Licence"), SX_BUTTON_NORMAL);
    sx_widget_on_change(lic, s2_licence, NULL);
    P.s2_get = sx_button_new(win, _("Download (5.9 GB)"), SX_BUTTON_ACCENT);
    sx_widget_on_change(P.s2_get, s2_download, NULL);
    sx_widget_disable(P.s2_get, 1);
    SxWidget *row[] = { P.s2_tick, lic, P.s2_get };
    form_line_left(f, row, 3);
    form_group(f, G_S2_BUSY);
    form_heading(f, "Fish Audio S2 Pro");
    P.s2_busy = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, P.s2_busy);
    form_group(f, 0);
    form_gap(f);
    /* where llama-server and S2 Pro are: as Chat's unless set */
    static char found_server[1200], found_dir[1200];
    char fp[1024];
    llama_server_path(fp, sizeof fp);
    if (*fp)
        snprintf(found_server, sizeof found_server, _("empty: %s (as Chat)"), fp);
    else
        snprintf(found_server, sizeof found_server, "%s", _("not found: install llama.cpp, or choose it"));
    llama_models_dir(fp, sizeof fp);
    snprintf(found_dir, sizeof found_dir, _("empty: %s (as Chat)"), fp);
    form_setting_path(f, N_("llama-server"), "ai", "voice-llama-server", found_server, "", 1);
    form_setting_path(f, N_("Voice models folder"), "ai", "voice-models", found_dir, "", 0);
    static const char *const MM[] = { "auto", "card", "ram" }, *const MM_N[] = { N_("Auto"), N_("graphics card"), N_("RAM") };
    form_setting_choice(f, N_("Audio part (mmproj)"), "ai", "voice-mmproj", MM, MM_N, 3, "auto");
    form_text(f, N_("In RAM the voice needs less graphics memory, but takes longer. Auto: RAM on cards up to 8 GB."));
    static const char *const IDLE[] = { "1", "5", "10", "defaults" },
                             *const IDLE_N[] = { N_("after 1 minute"), N_("after 5 minutes"), N_("after 10 minutes"),
                                                 N_("as in Defaults") };
    form_setting_choice(f, N_("Stop the voice when unused"), "ai", "voice-idle-stop", IDLE, IDLE_N, 4, "1");
    form_text(f, N_("Whether the voice and the chat model stay loaded together or take turns: AI → Defaults, "
                    "Models on this machine."));
    form_gap(f);
    form_heading(f, "slynxvoice");
    form_text(f, N_("Try a voice on any text, with moods and pauses, and set what each voice speaks with."));
    SxWidget *sv = sx_button_new(win, _("Open slynxvoice"), SX_BUTTON_NORMAL);
    sx_widget_on_change(sv, open_slynxvoice, NULL);
    form_line_left(f, &sv, 1);
}

static void load_voice(SysForm *f)
{
    form_theme_load(f);             /* the fields */
    load(f);
}

/* Search: where SearXNG and its settings are (what was found shows in the empty field) */
static void build_search(SysForm *f)
{
    build_kind(f, &SEARCH);
    form_gap(f);
    static char found_dir[1200], found_yml[1200];
    char fp[1024];
    if (search_found_folder(fp, sizeof fp))
        snprintf(found_dir, sizeof found_dir, _("empty: %s (found)"), fp);
    else
        snprintf(found_dir, sizeof found_dir, "%s", _("not found: the folder with searx/webapp.py"));
    if (search_found_settings(fp, sizeof fp))
        snprintf(found_yml, sizeof found_yml, _("empty: %s (found)"), fp);
    else
        snprintf(found_yml, sizeof found_yml, "%s", _("not found: SearXNG needs one to start"));
    form_setting_path(f, N_("SearXNG folder"), "ai", "searxng-folder", found_dir, "", 0);
    form_setting_path(f, N_("settings.yml"), "ai", "searxng-settings", found_yml, "", 1);
    P.json_note = sx_label_new(form_window(f), "", SX_LABEL_NORMAL);
    form_wide(f, P.json_note);
}

static void load_search(SysForm *f)
{
    form_theme_load(f);             /* the fields */
    load(f);
}

/* Listen: where whisper-server and its models are (what was found shows in the empty field) */
static void build_listen(SysForm *f)
{
    build_kind(f, &LISTEN);
    form_gap(f);
    static char found_server[1200], found_dir[1200];
    char fp[1024];
    if (listen_found_server(fp, sizeof fp))
        snprintf(found_server, sizeof found_server, _("empty: %s (found)"), fp);
    else
        snprintf(found_server, sizeof found_server, "%s", _("not found: build whisper.cpp, or choose it"));
    if (listen_found_models_dir(fp, sizeof fp))
        snprintf(found_dir, sizeof found_dir, _("empty: %s (found)"), fp);
    else
        snprintf(found_dir, sizeof found_dir, "%s", _("its ggml-*.bin files: not found yet"));
    form_setting_path(f, N_("whisper-server"), "ai", "whisper-server", found_server, "", 1);
    char prog[1024];
    listen_server_path(prog, sizeof prog);
    form_ai_server(f, prog, &TESTED_WHISPER);
    form_setting_path(f, N_("Models folder"), "ai", "whisper-models", found_dir, "", 0);
    /* the language spoken: each in its own language, so everyone finds theirs */
    static const char *const LANG[] = { "", "en", "de", "el", "es", "fr", "it", "pt", "nl", "pl", "ru", "zh", "ja" };
    static const char *const LANG_N[] = { N_("Auto detect"), "English", "Deutsch", "Ελληνικά", "Español",
                                          "Français", "Italiano", "Português", "Nederlands", "Polski", "Русский",
                                          "中文", "日本語" };
    form_setting_dropdown(f, N_("You speak"), "ai", "whisper-language", LANG, LANG_N,
                          (int) (sizeof LANG / sizeof LANG[0]), "");
    P.lang_note = sx_label_new(form_window(f), "", SX_LABEL_NORMAL);
    form_wide(f, P.lang_note);
    form_wide(f, sx_label_new(form_window(f), _("For the Whisper models found here; your own tools decide in their start line."),
                              SX_LABEL_DIM));
}

static void load_listen(SysForm *f)
{
    form_theme_load(f);             /* the fields */
    load(f);
}

const SysPage page_pictures = {
    .area = N_("AI"), .name = N_("Pictures"), .id = "ai/pictures",
    .words = "pictures images stable diffusion sd-server comfyui automatic1111 forge lora image server slynxart look",
    .about = "The image servers the AIs paint with.",
    .build = build_pictures, .load = load_pictures, .apply = form_theme_apply,
};
const SysPage page_voice = {
    .area = N_("AI"), .name = N_("Voice"), .id = "ai/voice",
    .words = "voice tts speech text to speech s2 pro fish audio llama-server piper read aloud slynxvoice",
    .about = "What reads answers aloud.",
    .build = build_voice, .load = load_voice, .apply = form_theme_apply,
};
const SysPage page_search = {
    .area = N_("AI"), .name = N_("Search"), .id = "ai/search",
    .words = "search web searxng search engine",
    .about = "The web search the AIs use.",

    .build = build_search, .load = load_search, .apply = form_theme_apply,
};
const SysPage page_listen = {
    .area = N_("AI"), .name = N_("Listen"), .id = "ai/listen",
    .words = "listen stt speech to text whisper dictation microphone talk",
    .about = "What turns your speech into text.",
    .build = build_listen, .load = load_listen, .apply = form_theme_apply,
};
