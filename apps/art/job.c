/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* One picture through sd-server's jobs (GET and POST …/jobs/<id>[/cancel]):
 *
 *   its server    the model chosen (or Defaults), started the slynxsys way when it doesn't run; the one
 *                 that runs on that port for another model goes first (tools.c)
 *   the LoRAs     put where the server takes them from (paint.c)
 *   the job       a server slynxsys built for Z-Image or Qwen-Image has a script (PICTURES_DGL): the picture
 *                 and its faces as a DGL job (POST /sdcpp/v1/dgl/jobs); else POST /sdcpp/v1/img_gen.
 *                 Asked every 0.7 s: its step; Stop cancels it there, the model stays loaded
 *   the picture   saved with how it was made. Whether a LoRA fitted is only in the server's log ("(0 /
 *                 480) LoRA tensors have been applied"): read for a server on this machine
 *   the time      from Paint to the saved picture, beside each step, kept with the picture */
#define _GNU_SOURCE
#include "job.h"
#include "../slynxsys/aiservers.h"
#include "../slynxsys/remote.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define START_SECONDS 300

static struct {
    SxApp *app;
    int busy, stopping, copying, meta, faced;
    PaintAsk ask;
    char dir[1100];
    Tool tool;
    PaintPut put[PAINT_LORAS];
    int n_put, at_put;
    char *body, url[600], id[128];
    int ticks, gone, misses;        /* waited for the server; it stopped meanwhile; asked in vain */
    long last_step;                 /* a DGL job samples twice with faces: a smaller step is the faces' turn */
    int faces;
    time_t used;
    long log_from;
    pid_t pid;                      /* curl or a copy, 0 none */
    int timer;
    char text[400];                 /* what it's doing, the time beside it every second */
    long long began;
    int clock;
    JobSays says;
    JobDone done;
} J;

int job_busy(void)
{
    return J.busy;
}

static void show_time(void)
{
    char t[32], line[480];
    paint_time((long) ((sx_now_ms() - J.began) / 1000), t, sizeof t);
    snprintf(line, sizeof line, "%s · %s", J.text, t);
    J.says(line);
}

static void told(const char *text)
{
    snprintf(J.text, sizeof J.text, "%s", text);
    show_time();
}

static void clock_on(SxApp *app, void *data)    /* once a second, on the second */
{
    (void) data;
    show_time();
    J.clock = sx_after(app, 1000 - (int) ((sx_now_ms() - J.began) % 1000), clock_on, NULL);
}

static void clock_off(void)
{
    if (J.clock)
        sx_after_cancel(J.app, J.clock);
    J.clock = 0;
}

static void finish(const char *picture, const char *why, unsigned misfit)
{
    if (J.timer)
        sx_after_cancel(J.app, J.timer);
    clock_off();
    tool_busy(&J.tool, 0);
    remote_tool_used(&J.tool);      /* its idle stop counts from here */
    free(J.body);
    J.body = NULL;
    J.busy = J.timer = 0;
    J.pid = 0;
    J.done(picture, picture ? NULL : why, misfit);
}

static int stopped(void)            /* asked to stop before the server had the job */
{
    if (J.stopping && !*J.id) {
        finish(NULL, "", 0);
        return 1;
    }
    return 0;
}

static void after(int ms, void (*cb)(SxApp *, void *))
{
    J.timer = sx_after(J.app, ms, cb, NULL);
}

/* ---- did the LoRAs fit ---- */
static long log_size(void)
{
    char p[1300];
    FILE *f = !*J.tool.remote && tool_log(&J.tool, p, sizeof p) ? fopen(p, "re") : NULL;
    if (!f)
        return 0;
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
    fclose(f);
    return n;
}

static unsigned misfits(void)
{
    char p[1300], line[2400];
    unsigned none = 0, some = 0;
    FILE *f = J.n_put && !*J.tool.remote && tool_log(&J.tool, p, sizeof p) ? fopen(p, "re") : NULL;
    if (!f)
        return 0;
    if (J.log_from > log_size())
        J.log_from = 0;             /* a new log: the server was started anew */
    fseek(f, J.log_from, SEEK_SET);
    while (fgets(line, sizeof line, f)) {
        const char *at = strstr(line, "LoRA tensors have been applied"), *open = strchr(line, '(');
        long used, all;
        if (!at || !open || open > at || sscanf(open, "(%ld / %ld)", &used, &all) != 2)
            continue;
        for (int i = 0; i < J.n_put; i++)
            if (strstr(at, J.put[i].rel)) {
                if (used > 0)
                    some |= 1u << i;
                else
                    none |= 1u << i;
            }
    }
    fclose(f);
    return none & ~some;            /* it goes over the model's parts one by one: 0 for some is fine */
}

/* ---- the job ---- */
static void ask_again(SxApp *app, void *data);

static const char *error_of(SxJson *j)
{
    SxJson *e = sx_json_get(j, "error");
    const char *m = sx_json_str(sx_json_get(e, "message"));
    return m && *m ? m : sx_json_str(e) ? sx_json_str(e) : _("The picture server had a problem: see its log.");
}

static void answered(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    SxJson *j = code == 0 && out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    const char *st = sx_json_str(sx_json_get(j, "status"));
    char t[400];
    if (!st) {
        sx_json_free(j);
        if (++J.misses > 8)
            finish(NULL, _("The picture server is gone."), 0);
        else
            after(700, ask_again);
        return;
    }
    J.misses = 0;
    if (!strcmp(st, "completed")) {
        char rel[200], path[1400], err[300];
        if (paint_save(out, J.dir, rel, sizeof rel, err, sizeof err) || !sx_fits(path, "%s/%s", J.dir, rel))
            finish(NULL, _("The picture couldn't be saved."), 0);
        else {
            J.ask.seconds = (long) ((sx_now_ms() - J.began + 500) / 1000);
            if (J.ask.seconds < 1)
                J.ask.seconds = 1;
            paint_note_write(path, &J.ask, *J.tool.remote ? J.tool.remote : "this machine");
            if (J.meta) {
                PaintAsk a = J.ask;
                if (!J.faced)       /* no script, or no face detector: none were painted again */
                    a.facefix = PAINT_FACES_OFF;
                paint_embed(path, &a, &J.tool);
            }
            finish(path, NULL, misfits());
        }
    } else if (!strcmp(st, "failed") || !strcmp(st, "cancelled")) {
        snprintf(t, sizeof t, "%s", J.stopping || !strcmp(st, "cancelled") ? "" : error_of(j));
        finish(NULL, t, 0);
    } else {
        SxJson *p = sx_json_get(j, "preview"), *g = sx_json_get(j, "progress");
        long step = sx_json_int(sx_json_get(p, "step"), 0), all = sx_json_int(sx_json_get(p, "total_steps"), 0);
        if (!p && !strcmp(sx_json_str_or(sx_json_get(g, "stage"), ""), "sampling")) {     /* a DGL job */
            step = sx_json_int(sx_json_get(g, "completed"), 0);
            all = sx_json_int(sx_json_get(g, "total"), 0);
            if (step > 0 && step < J.last_step)
                J.faces = 1;
            if (step > 0)
                J.last_step = step;
        }
        if (J.stopping)
            snprintf(t, sizeof t, "%s", _("Stopping …"));
        else if (J.faces)
            snprintf(t, sizeof t, "%s", _("Faces …"));
        else if (step > 0 && all > 0)
            snprintf(t, sizeof t, _("%ld of %ld"), step, all);
        else
            snprintf(t, sizeof t, "%s", _("Painting …"));
        told(t);
        if (time(NULL) - J.used > 20) {     /* a long one isn't an idle server */
            remote_tool_used(&J.tool);
            J.used = time(NULL);
        }
        after(700, ask_again);
    }
    sx_json_free(j);
}

static void ask_again(SxApp *app, void *data)
{
    (void) data;
    J.timer = 0;
    char url[800];
    snprintf(url, sizeof url, "%s/sdcpp/v1/jobs/%s", J.tool.address, J.id);
    char *argv[] = { "curl", "-s", "--max-time", "20", url, NULL };
    J.pid = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, answered, NULL);
    if (J.pid <= 0)
        finish(NULL, _("curl didn't start."), 0);
}

static void cancel_there(void)
{
    char url[800];
    snprintf(url, sizeof url, "%s/sdcpp/v1/jobs/%s/cancel", J.tool.address, J.id);
    char *argv[] = { "curl", "-s", "--max-time", "10", "-o", "/dev/null", "-X", "POST", "-d", "", url, NULL };
    sx_spawn(argv, NULL);
}

static void posted(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    const char *nl = out ? strrchr(out, '\n') : NULL;
    int http = nl ? atoi(nl + 1) : 0;
    SxJson *j = nl ? sx_json_parse(out, (size_t) (nl - out), NULL) : NULL;
    const char *id = sx_json_str(sx_json_get(j, "id"));
    char why[400];
    if (code == 0 && id && strlen(id) < sizeof J.id) {
        snprintf(J.id, sizeof J.id, "%s", id);
        if (J.stopping)
            cancel_there();
        told(_("Painting …"));
        after(300, ask_again);
    } else {
        snprintf(why, sizeof why, "%s",
                 code != 0 ? _("The picture server didn't answer.")
                 : http == 404 || http == 405 ? _("The picture server is too old, or not sd-server.") : error_of(j));
        finish(NULL, why, 0);
    }
    sx_json_free(j);
}

static void next(void);
static void script_got(SxApp *app, int code, const char *out, void *data);

static void put_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out; (void) data;
    J.pid = J.copying = 0;
    if (stopped())
        return;
    if (code != 0)
        finish(NULL, _("Couldn't copy the LoRA."), 0);
    else
        next();
}

static void next(void)              /* the server runs: the LoRAs, then the job */
{
    while (J.at_put < J.n_put) {
        const PaintPut *p = &J.put[J.at_put++];
        char *argv[8];
        if (!*p->there)
            continue;
        told(_("Copying the LoRA …"));
        paint_put_argv(&J.tool, p, argv);
        J.pid = sx_run_async(J.app, argv, NULL, NULL, SX_RUN_QUIET, put_done, NULL);
        J.copying = J.pid > 0;
        if (!J.copying)
            finish(NULL, _("Couldn't copy the LoRA."), 0);
        return;
    }
    char url[800];                  /* its script, when slynxsys built it (Z-Image, Qwen-Image) */
    snprintf(url, sizeof url, "%s/sdcpp/v1/dgl/script?name=" PICTURES_DGL, J.tool.address);
    char *argv[] = { "curl", "-s", "--max-time", "20", url, NULL };
    J.pid = sx_run_async(J.app, argv, NULL, NULL, SX_RUN_QUIET, script_got, NULL);
    if (J.pid <= 0)
        finish(NULL, _("curl didn't start."), 0);
}

static void script_got(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    if (stopped())
        return;
    char *script = code == 0 ? paint_dgl_script(out) : NULL;
    J.faced = script && !strstr(script, "face_path = \"\"");
    if (script) {                   /* the DGL way: the picture, then its faces */
        char err[300] = "";
        free(J.body);
        J.body = paint_dgl_request(&J.ask, &J.tool, script, J.tool.address, "", J.url, sizeof J.url, J.put, &J.n_put,
                                   err, sizeof err);
        free(script);
        if (!J.body) {
            finish(NULL, err, 0);
            return;
        }
    }
    J.log_from = log_size();
    char *argv[] = { "curl", "-s", "--max-time", "60", "-w", "\n%{http_code}", "-H", "Content-Type: application/json",
                     "--data-binary", "@-", J.url, NULL };
    J.pid = sx_run_async(J.app, argv, J.body, NULL, SX_RUN_QUIET, posted, NULL);
    if (J.pid <= 0)
        finish(NULL, _("curl didn't start."), 0);
}

static void wait_server(SxApp *app, void *data)
{
    (void) app; (void) data;
    J.timer = 0;
    if (stopped())
        return;
    int st = tool_state(&J.tool);
    J.gone = st == TOOL_STOPPED ? J.gone + 1 : 0;
    if (st == TOOL_RUNNING)
        next();
    else if (J.gone > 4 || ++J.ticks > START_SECONDS)
        finish(NULL, _("The picture server didn't start: see its log (slynxsys → AI → Pictures)."), 0);
    else
        after(1000, wait_server);
}

static void begin(SxApp *app, void *data)   /* its own turn: "Starting …" is on the screen already */
{
    (void) app; (void) data;
    J.timer = 0;
    if (stopped())
        return;
    if (tool_state(&J.tool) == TOOL_STOPPED) {
        static Tool all[TOOL_MAX];
        char msg[300];
        if (!tool_start(all, tools_load(all, TOOL_MAX), &J.tool, msg, sizeof msg)) {
            finish(NULL, msg, 0);
            return;
        }
    }
    wait_server(J.app, NULL);
}

int job_start(SxApp *app, const PaintAsk *ask, const char *dir, int meta, JobSays says, JobDone done, char *msg, size_t n)
{
    if (J.busy)
        return 0;
    memset(&J, 0, sizeof J);
    J.app = app;
    J.ask = *ask;
    J.meta = meta;
    J.says = says;
    J.done = done;
    if (!ai_helper(TOOL_KIND_PICTURES, ask->model, NULL, &J.tool)) {
        if (*ask->model == '@')
            snprintf(msg, n, _("%s doesn't answer."), ask->model + 1);
        else
            snprintf(msg, n, "%s", _("No picture server (slynxsys → AI → Pictures)."));
        return 0;
    }
    if (*ask->model && *ask->model != '@' && strcmp(J.tool.id, ask->model)) {   /* never quietly another one */
        snprintf(msg, n, "%s", _("That model isn't here now: choose another."));
        return 0;
    }
    for (int i = 0; i < ask->n_loras; i++) {
        char p[1400];
        paint_lora_path("", &ask->lora[i], p, sizeof p);
        if (access(p, R_OK) != 0) {
            const char *b = strrchr(p, '/');
            snprintf(msg, n, _("%s isn't there any more."), b ? b + 1 : p);
            return 0;
        }
    }
    snprintf(J.dir, sizeof J.dir, "%s", dir);
    J.body = paint_request(&J.ask, &J.tool, J.tool.address, "", PAINT_JOB, J.url, sizeof J.url, J.put, &J.n_put);
    J.busy = 1;
    J.used = time(NULL);
    tool_busy(&J.tool, 1);
    char t[300];
    snprintf(t, sizeof t, _("Starting %s …"), J.tool.title);
    J.began = sx_now_ms();
    told(t);
    J.clock = sx_after(app, 1000, clock_on, NULL);
    after(1, begin);
    return 1;
}

void job_stop(void)
{
    if (!J.busy || J.stopping)
        return;
    J.stopping = 1;
    told(_("Stopping …"));
    if (*J.id)
        cancel_there();
    else if (J.copying && J.pid > 0)
        kill(-J.pid, SIGTERM);      /* a copy to another machine */
}

void job_leave(void)
{
    if (!J.busy)
        return;
    clock_off();
    if (*J.id)
        cancel_there();
    else if (J.pid > 0)
        kill(-J.pid, SIGTERM);
    tool_busy(&J.tool, 0);
    J.busy = 0;
}
