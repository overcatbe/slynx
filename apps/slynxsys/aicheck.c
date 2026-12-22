/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The AI check: slynxsys --ai check [--models | --all] [ID …], also what the Check tab (pages/aicheck.c) runs.
 *
 *   llama.cpp             the chat model that runs, else Defaults' (else the first): a short answer, then a tool
 *                         call (what AIcoveSX needs for web, files, pictures)
 *   stable-diffusion.cpp  Defaults' picture model of this machine: one small picture (its script with faces, the
 *                         plain way without one), kept in ~/.cache/slynx/ai-check/
 *   whisper.cpp           a second of silence: it has to answer
 *   voice                 S2 Pro: it has to start & answer (speaking needs a voice of yours: not checked)
 *   searxng               one query ("weather"): results have to come back
 *   --models              every chat model, picture model, whisper model, voice: the same each (--all: the servers
 *                         too); afterwards the chat model that ran before starts again
 *
 * Before each one all of this machine's AI servers are stopped (Stop all, but nothing on another machine, nothing in
 * the middle of its work: then it's "busy"): the memory is free, a failed one failed by itself. So at the end too.
 * Only this machine's servers (each machine checks its own). Each started the slynxsys way (remote_local_start),
 * waited for, asked with curl. Every result goes into ~/.cache/slynx/ai-check.json at once (written anew, then
 * renamed), the one being checked into ai-check.run ("pid id"): the tab reads both every second. A failed one says
 * why: the server's answer, else its log (aiwhy.c), what the log said meanwhile is kept in ai-check/<id>.log. */
#define _GNU_SOURCE
#include "aicheck.h"
#include "aiservers.h"
#include "aiwhy.h"
#include "llama.h"
#include "remote.h"
#include "tools.h"
#include "../art/paint.h"
#include "slynx.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_CHECKS 160
#define START_WAIT 300                  /* s for a server or model to come up */
#define PICTURE_WAIT 900                /* s for a picture (the processor alone is slow) */

static void cache_path(const char *name, char *out, size_t n)
{
    const char *h = getenv("HOME");
    snprintf(out, n, "%s/.cache/slynx/%s", h ? h : "", name);
}

void aicheck_chat_id(const char *launcher, char *out, size_t n)
{
    snprintf(out, n, "chat:%.120s", launcher);         /* (a launcher's id: 95 at most) */
}

/* ---- the results file ---- */
int aicheck_results(AiCheck *out, int max, char *running, size_t rn, int *pid)
{
    char p[1100];
    int n = 0;
    if (running)
        *running = 0;
    if (pid)
        *pid = 0;
    cache_path("ai-check.json", p, sizeof p);
    SxJson *j = sx_json_read_file(p, NULL);
    for (size_t i = 0; j && i < sx_json_len(j) && n < max; i++) {
        SxJson *o = sx_json_at(j, i);
        AiCheck *c = &out[n++];
        memset(c, 0, sizeof *c);
        snprintf(c->id, sizeof c->id, "%s", sx_json_str_or(sx_json_get(o, "id"), ""));
        c->done = 1;
        c->result = (int) sx_json_int(sx_json_get(o, "result"), 0);
        c->secs = (int) sx_json_int(sx_json_get(o, "secs"), 0);
        snprintf(c->why, sizeof c->why, "%s", sx_json_str_or(sx_json_get(o, "why"), ""));
        snprintf(c->picture, sizeof c->picture, "%s", sx_json_str_or(sx_json_get(o, "picture"), ""));
        snprintf(c->what, sizeof c->what, "%s", sx_json_str_or(sx_json_get(o, "what"), ""));
        snprintf(c->log, sizeof c->log, "%s", sx_json_str_or(sx_json_get(o, "log"), ""));
    }
    sx_json_free(j);
    cache_path("ai-check.run", p, sizeof p);
    FILE *f = fopen(p, "re");
    char line[300];
    if (f && fgets(line, sizeof line, f)) {
        int who = 0;
        char id[200] = "";
        if (sscanf(line, "%d %199[^\n]", &who, id) >= 1 && who > 0 && kill(who, 0) == 0) {
            if (running)
                snprintf(running, rn, "%s", id);
            if (pid)
                *pid = who;
        }
    }
    if (f)
        fclose(f);
    return n;
}

int aicheck_line(const AiCheck *c, char *out, size_t n)
{
    switch (c->result) {
    case AICHECK_OK:
        snprintf(out, n, _("✔ %d s"), c->secs);
        return 0;
    case AICHECK_PARTLY:
        snprintf(out, n, "! %d s · %s", c->secs, c->why);
        return 1;
    case AICHECK_NONE:
        snprintf(out, n, "– %s", c->why);
        return 0;
    default:
        snprintf(out, n, "%s %s", c->result == AICHECK_OLD ? "↑" : "✘", c->why);
        return 2;
    }
}

const AiCheck *aicheck_find(const AiCheck *all, int n, const char *id)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(all[i].id, id))
            return &all[i];
    return NULL;
}

static void keep(const AiCheck *c)
{
    static AiCheck all[MAX_CHECKS];
    int n = aicheck_results(all, MAX_CHECKS, NULL, 0, NULL), i = 0;
    while (i < n && strcmp(all[i].id, c->id))
        i++;
    if (i == n && n < MAX_CHECKS)
        n++;
    if (i < n)
        all[i] = *c;
    SxJson *a = sx_json_new_array();
    for (int k = 0; k < n; k++) {
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "id", sx_json_new_string(all[k].id));
        sx_json_set(o, "result", sx_json_new_int(all[k].result));
        sx_json_set(o, "secs", sx_json_new_int(all[k].secs));
        sx_json_set(o, "why", sx_json_new_string(all[k].why));
        sx_json_set(o, "picture", sx_json_new_string(all[k].picture));
        sx_json_set(o, "what", sx_json_new_string(all[k].what));
        sx_json_set(o, "log", sx_json_new_string(all[k].log));
        sx_json_push(a, o);
    }
    char p[1100], tmp[1200];
    cache_path("ai-check.json", p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    sx_mkdirs_for(p, 0755);
    if (sx_json_write_file(tmp, a, 0) == 0)       /* never half a file for the tab that reads it */
        rename(tmp, p);
    sx_json_free(a);
}

static void now_checking(const char *id)
{
    char p[1100];
    cache_path("ai-check.run", p, sizeof p);
    if (!id) {
        unlink(p);
        return;
    }
    sx_mkdirs_for(p, 0755);
    FILE *f = fopen(p, "we");
    if (f) {
        fprintf(f, "%d %s\n", (int) getpid(), id);
        fclose(f);
    }
}

/* ---- asking: curl, its answer as JSON ---- */
static SxJson *ask(const char *url, const char *body, const char *secs, int *http)
{
    char *post[] = { "curl", "-s", "--max-time", (char *) secs, "-w", "\n%{http_code}", "-H",
                     "Content-Type: application/json", "--data-binary", "@-", (char *) url, NULL };
    char *get[] = { "curl", "-s", "--max-time", (char *) secs, "-w", "\n%{http_code}", (char *) url, NULL };
    char *out = NULL;
    *http = 0;
    int code = sx_run(body ? post : get, body, NULL, SX_RUN_QUIET, &out);
    char *nl = out ? strrchr(out, '\n') : NULL;
    SxJson *j = NULL;
    if (code == 0 && nl) {
        *http = atoi(nl + 1);
        j = sx_json_parse(out, (size_t) (nl - out), NULL);
    }
    sx_run_free(out);
    return j;
}

/* ---- waiting for a server ---- */
static int llama_up(void)
{
    char url[100];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/health", LLAMA_PORT);
    for (int i = 0; i < START_WAIT; i++) {
        int http;
        SxJson *j = ask(url, NULL, "5", &http);
        sx_json_free(j);
        if (http == 200)
            return 1;
        if (i > 5 && !llama_running(NULL, 0))
            return 0;           /* it ended: why is in its log */
        sleep(1);
    }
    return 0;
}

static int tool_up(const Tool *t)
{
    int gone = 0;
    for (int i = 0; i < START_WAIT; i++) {
        int st = tool_state(t);
        if (st == TOOL_RUNNING)
            return 1;
        gone = st == TOOL_STOPPED ? gone + 1 : 0;
        if (gone > 5)
            return 0;
        sleep(1);
    }
    return 0;
}

/* ---- why it failed ---- */
static struct {
    char path[1200];                    /* the log of the server being checked */
    long from;                          /* … from here on: what it said during this check */
    int old;                            /* the server is older than the tested one */
} LOG;

static void log_from_here(const char *path, int runs)
{
    struct stat st;
    snprintf(LOG.path, sizeof LOG.path, "%s", path);
    LOG.from = runs && stat(path, &st) == 0 ? (long) st.st_size : 0;    /* started now: a new log */
}

static void keep_log(AiCheck *c, const char *said)
{
    char name[200], path[1200];
    snprintf(name, sizeof name, "ai-check/%.128s.log", c->id);
    for (char *p = name + 9; *p; p++)
        if (*p == '/' || *p == ':')
            *p = '-';
    cache_path(name, path, sizeof path);
    sx_mkdirs_for(path, 0755);
    FILE *f = fopen(path, "we");
    if (!f)
        return;
    int ok = fputs(said, f) >= 0;
    if (fclose(f) == 0 && ok)
        snprintf(c->log, sizeof c->log, "%s", path);
}

/* said: the server's own answer (NULL none), then its log, then what we saw (else_) */
static void failed(AiCheck *c, const char *said, const char *else_)
{
    char why[300] = "";
    int update = said && *said ? ai_why(said, LOG.old, why, sizeof why) : 0;
    char *log = *LOG.path ? ai_log_read(LOG.path, LOG.from) : NULL;
    if (!*why && said && *said)
        snprintf(why, sizeof why, "%.200s", said);
    if (!*why)
        update = ai_why(log, LOG.old, why, sizeof why);
    c->result = update ? AICHECK_OLD : AICHECK_FAILED;
    snprintf(c->why, sizeof c->why, "%s", *why ? why : else_);
    if (log && *log)
        keep_log(c, log);
    free(log);
}

/* a server or model started; 0 no, why in c */
static int start(const char *id, AiCheck *c)
{
    char msg[600] = "";
    int ok = remote_local_start(id, 1, msg, sizeof msg);
    if (ok < 0)
        snprintf(c->why, sizeof c->why, "%s", _("busy: try again later"));
    else if (!ok)
        snprintf(c->why, sizeof c->why, "%.299s", *msg ? msg : _("didn't start"));
    return ok > 0;
}

static int helper_up(const Tool *t, AiCheck *c)
{
    char log[1200];
    int there = tool_log(t, log, sizeof log);   /* (the path is set in any case) */
    log_from_here(log, there && tool_state(t) == TOOL_RUNNING);
    if (!start(t->id, c))
        return 0;
    if (tool_up(t))
        return 1;
    failed(c, NULL, _("didn't start"));
    return 0;
}

/* ---- each kind ---- */
static int find_launcher_of(const char *id, Launcher *out)
{
    static Launcher l[256];
    int n = llama_launchers_load(l, 256);
    for (int i = 0; i < n; i++)
        if ((!id && l[i].present) || (id && !strcmp(l[i].id, id))) {
            *out = l[i];
            return 1;
        }
    return 0;
}

static int running_launcher(Launcher *out)
{
    static Launcher l[256];
    char runs[1100], file[1100];
    if (!llama_running(runs, sizeof runs))
        return 0;
    int n = llama_launchers_load(l, 256);
    for (int i = 0; i < n; i++) {
        llama_file(l[i].model, file, sizeof file);
        if (*l[i].model && !strcmp(file, runs)) {
            *out = l[i];
            return 1;
        }
    }
    return 0;
}

/* what a server says went wrong: {"error": "…"} or {"error": {"message": "…"}}; NULL nothing */
static const char *error_in(SxJson *j)
{
    SxJson *e = sx_json_get(j, "error");
    const char *m = sx_json_str(sx_json_get(e, "message"));
    return m ? m : sx_json_str(e);
}

static void check_chat(const Launcher *l, AiCheck *c)
{
    snprintf(c->what, sizeof c->what, "%s", l->name);
    char log[1200], prog[1024];
    llama_server_path(prog, sizeof prog);
    LOG.old = ai_server_old(prog, &TESTED_LLAMA) == 1;
    llama_log(log, sizeof log);
    log_from_here(log, 0);
    if (!start(l->id, c))
        return;
    if (!llama_up()) {
        failed(c, NULL, _("didn't start"));
        return;
    }
    char url[100];
    int http;
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/chat/completions", LLAMA_PORT);
    const char *say = "{\"messages\":[{\"role\":\"user\",\"content\":\"Answer with one word: ready\"}],"
                      "\"max_tokens\":600,\"temperature\":0}";
    SxJson *j = ask(url, say, "300", &http);
    SxJson *m = sx_json_get(sx_json_at(sx_json_get(j, "choices"), 0), "message");
    const char *text = sx_json_str(sx_json_get(m, "content")), *thought = sx_json_str(sx_json_get(m, "reasoning_content"));
    int answers = http == 200 && ((text && *text) || (thought && *thought));
    llama_used();
    if (!answers)
        failed(c, error_in(j), _("no answer"));
    sx_json_free(j);
    if (!answers)
        return;
    const char *tool = "{\"messages\":[{\"role\":\"user\",\"content\":\"What time is it? Use the tool.\"}],"
                       "\"tools\":[{\"type\":\"function\",\"function\":{\"name\":\"get_time\",\"description\":"
                       "\"The current time.\",\"parameters\":{\"type\":\"object\",\"properties\":{}}}}],"
                       "\"max_tokens\":800,\"temperature\":0}";
    j = ask(url, tool, "300", &http);
    m = sx_json_get(sx_json_at(sx_json_get(j, "choices"), 0), "message");
    int calls = http == 200 && sx_json_len(sx_json_get(m, "tool_calls")) > 0;
    sx_json_free(j);
    c->result = calls ? AICHECK_OK : AICHECK_PARTLY;
    if (!calls)
        snprintf(c->why, sizeof c->why, "%s", _("doesn't call tools"));
}

static void check_picture(const Tool *t, AiCheck *c)
{
    snprintf(c->what, sizeof c->what, "%s", t->title);
    if (!helper_up(t, c))
        return;
    tool_busy(t, 1);
    PaintAsk a;
    PaintPut put[PAINT_LORAS];
    int n_put = 0, http;
    paint_init(&a);
    snprintf(a.shape, sizeof a.shape, "square");
    snprintf(a.desc, sizeof a.desc, "a red apple on a wooden table");
    char url[800], err[300] = "", said[400] = "", sl[800], *body = NULL, *script = NULL, *out = NULL;
    snprintf(sl, sizeof sl, "%s/sdcpp/v1/dgl/script?name=" PICTURES_DGL, t->address);
    char *get[] = { "curl", "-s", "--max-time", "20", sl, NULL };
    if (sx_run(get, NULL, NULL, SX_RUN_QUIET, &out) == 0)
        script = paint_dgl_script(out);
    sx_run_free(out);
    out = NULL;
    SxJson *j = NULL;
    if (script) {                       /* the DGL way: a job, asked every 2 s */
        body = paint_dgl_request(&a, t, script, t->address, "", url, sizeof url, put, &n_put, err, sizeof err);
        free(script);
        j = body ? ask(url, body, "60", &http) : NULL;
        const char *id = sx_json_str(sx_json_get(j, "id"));
        char job[800] = "";
        if (id)
            snprintf(job, sizeof job, "%s/sdcpp/v1/jobs/%s", t->address, id);
        else                            /* refused at once: why */
            snprintf(said, sizeof said, "%s", error_in(j) ? error_in(j) : "");
        sx_json_free(j);
        j = NULL;
        for (int i = 0; *job && i < PICTURE_WAIT / 2; i++) {
            sleep(2);
            sx_json_free(j);
            j = ask(job, NULL, "20", &http);
            const char *st = sx_json_str(sx_json_get(j, "status"));
            if (st && (!strcmp(st, "completed") || !strcmp(st, "failed") || !strcmp(st, "cancelled")))
                break;
            if (i % 10 == 9)
                tool_used(t);
        }
    } else {                            /* FLUX.2, another image server: the plain way */
        body = paint_request(&a, t, t->address, "", PAINT_PLAIN, url, sizeof url, put, &n_put);
        char *post[] = { "curl", "-s", "--max-time", "900", "-H", "Content-Type: application/json", "--data-binary",
                         "@-", url, NULL };
        if (sx_run(post, body, NULL, SX_RUN_QUIET, &out) == 0)
            j = sx_json_parse(out, (size_t) -1, NULL);
        sx_run_free(out);
    }
    tool_busy(t, 0);
    tool_used(t);
    char dir[1100], rel[200], save_err[300];
    cache_path("ai-check", dir, sizeof dir);
    char *json = j ? sx_json_write(j, 0) : NULL;
    if (error_in(j))
        snprintf(said, sizeof said, "%s", error_in(j));
    sx_json_free(j);
    if (!body && *err)
        snprintf(c->why, sizeof c->why, "%s", err);
    else if (!json || paint_save(json, dir, rel, sizeof rel, save_err, sizeof save_err))
        failed(c, said, _("no picture"));
    else if (!sx_fits(c->picture, "%s/%s", dir, rel))
        snprintf(c->why, sizeof c->why, "%s", _("no picture"));
    else
        c->result = AICHECK_OK;
    free(json);
    free(body);
}

/* a second of silence as a WAV file (16 kHz, 16 bit, mono) */
static int silence(const char *path)
{
    FILE *f = fopen(path, "we");
    if (!f)
        return 0;
    unsigned char h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                            0x80, 0x3e, 0, 0, 0, 0x7d, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0 };
    unsigned data = 32000, riff = data + 36;
    memcpy(h + 4, &riff, 4);
    memcpy(h + 40, &data, 4);
    int ok = fwrite(h, 1, 44, f) == 44;
    for (unsigned i = 0; ok && i < data; i++)
        ok = fputc(0, f) != EOF;
    return fclose(f) == 0 && ok;
}

static void check_listen(const Tool *t, AiCheck *c)
{
    snprintf(c->what, sizeof c->what, "%s", t->title);
    if (!helper_up(t, c))
        return;
    char wav[1100], file[1200], url[600], *out = NULL;
    cache_path("ai-check/silence.wav", wav, sizeof wav);
    sx_mkdirs_for(wav, 0755);
    snprintf(file, sizeof file, "file=@%s", wav);
    snprintf(url, sizeof url, "%s/inference", t->address);
    char *argv[] = { "curl", "-s", "--max-time", "120", "-F", file, "-F", "response_format=json", url, NULL };
    int ok = silence(wav) && sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 && out;
    SxJson *j = ok ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    ok = j && sx_json_get(j, "text");
    tool_used(t);
    if (ok)
        c->result = AICHECK_OK;
    else
        failed(c, error_in(j), _("no answer"));
    sx_json_free(j);
    sx_run_free(out);
}

static void check_voice(const Tool *t, AiCheck *c)
{
    snprintf(c->what, sizeof c->what, "%s", t->title);
    if (!helper_up(t, c))
        return;
    tool_used(t);
    c->result = AICHECK_OK;
}

static void check_search(const Tool *t, AiCheck *c)
{
    snprintf(c->what, sizeof c->what, "%s", t->title);
    if (!helper_up(t, c))
        return;
    char url[600];
    int http;
    snprintf(url, sizeof url, "%s/search?q=weather&format=json", t->address);
    SxJson *j = ask(url, NULL, "30", &http);
    int found = http == 200 && sx_json_len(sx_json_get(j, "results")) > 0;
    sx_json_free(j);
    tool_used(t);
    if (found)
        c->result = AICHECK_OK;
    else
        snprintf(c->why, sizeof c->why, "%s", _("no results"));
}

/* this machine's helper for a kind: Defaults' when it's here, else the first one here */
static int local_helper(int kind, Tool *out)
{
    static Tool t[TOOL_MAX];
    char want[200];
    ai_server_choice(kind, want, sizeof want);      /* "@host": another machine's, so the one here */
    int nt = tools_load(t, TOOL_MAX), first = -1, running = -1;
    for (int i = 0; i < nt; i++) {
        if (!*t[i].address || *t[i].remote || tool_kind(t[i].id) != kind)
            continue;
        if (!strcmp(t[i].id, want)) {
            *out = t[i];
            return 1;
        }
        if (first < 0)
            first = i;
        if (running < 0 && tool_state(&t[i]) == TOOL_RUNNING)
            running = i;
    }
    int k = running >= 0 ? running : first;
    if (k >= 0)
        *out = t[k];
    return k >= 0;
}

/* ---- a clean start ---- */
static Launcher RAN;                    /* the chat model that ran before the check */
static int HAD;

static int model_busy(void)             /* somebody's answer comes: connected for a while, not just asked if it runs */
{
    for (int i = 0; i < 5; i++) {
        if (!llama_running(NULL, 0) || !port_in_use(LLAMA_PORT))
            return 0;
        usleep(200000);
    }
    return 1;
}

static int stoppable(const Tool *t)     /* an AI helper of this machine that Stop all stops, and it runs */
{
    return !*t->remote && t->stop_all && tool_kind(t->id) != TOOL_KIND_NONE && tool_state(t) >= TOOL_STARTING;
}

/* the AI servers here stopped, their memory free again; 0: one is in the middle of its work, all go on */
static int stop_all_here(void)
{
    static Tool all[TOOL_MAX];
    char msg[600];
    int n = tools_load(all, TOOL_MAX), busy = model_busy();
    tool_busy_ask = 1;
    for (int i = 0; i < n && !busy; i++)
        busy = stoppable(&all[i]) && tool_is_busy(&all[i]);
    tool_busy_ask = 0;
    if (busy)
        return 0;
    if (llama_running(NULL, 0) && !llama_stop_wait(msg, sizeof msg))
        llama_stop_wait(msg, sizeof msg);           /* (told twice, llama-server ends at once) */
    for (int i = 0; i < n; i++)
        if (stoppable(&all[i])) {
            tool_stop(&all[i], msg, sizeof msg);
            for (int k = 0; k < 100 && tool_state(&all[i]) >= TOOL_STARTING; k++)   /* 10 s */
                usleep(100000);
        }
    return 1;
}

static void check_one(const char *id, AiCheck *c)
{
    memset(c, 0, sizeof *c);
    snprintf(c->id, sizeof c->id, "%.127s", id);
    c->result = AICHECK_FAILED;
    memset(&LOG, 0, sizeof LOG);
    now_checking(id);
    time_t began = time(NULL);
    Launcher l;
    Tool t;
    static Tool all[TOOL_MAX];
    int kind = -1;
    if (!stop_all_here()) {
        snprintf(c->why, sizeof c->why, "%s", _("busy: try again later"));
    } else if (!strcmp(id, AICHECK_LLAMA)) {
        const char *want = sx_setting_get("ai", "chat-model");
        if (HAD)
            l = RAN;
        if (HAD || find_launcher_of(want && *want ? want : NULL, &l) || find_launcher_of(NULL, &l))
            check_chat(&l, c);
        else {
            c->result = AICHECK_NONE;
            snprintf(c->why, sizeof c->why, "%s", _("no chat model here"));
        }
    } else if (!strncmp(id, "chat:", 5)) {
        if (find_launcher_of(id + 5, &l))
            check_chat(&l, c);
        else
            snprintf(c->why, sizeof c->why, "%s", _("not here any more"));
    } else {
        int found = 0;
        if (!strcmp(id, AICHECK_SD))
            kind = TOOL_KIND_PICTURES, found = local_helper(kind, &t);
        else if (!strcmp(id, AICHECK_WHISPER))
            kind = TOOL_KIND_LISTEN, found = local_helper(kind, &t);
        else if (!strcmp(id, AICHECK_VOICE))
            kind = TOOL_KIND_VOICE, found = local_helper(kind, &t);
        else if (!strcmp(id, AICHECK_SEARCH))
            kind = TOOL_KIND_SEARCH, found = local_helper(kind, &t);
        else {
            int n = tools_load(all, TOOL_MAX);
            for (int i = 0; i < n && !found; i++)
                if (!strcmp(all[i].id, id) && !*all[i].remote)
                    t = all[i], found = 1, kind = tool_kind(id);
        }
        char prog[1024] = "";
        if (kind == TOOL_KIND_PICTURES)
            pictures_server_path(prog, sizeof prog), LOG.old = ai_server_old(prog, &TESTED_SD) == 1;
        else if (kind == TOOL_KIND_LISTEN)
            listen_server_path(prog, sizeof prog), LOG.old = ai_server_old(prog, &TESTED_WHISPER) == 1;
        else if (kind == TOOL_KIND_VOICE)
            voice_server_path(prog, sizeof prog), LOG.old = ai_server_old(prog, &TESTED_LLAMA) == 1;
        if (!found) {
            c->result = AICHECK_NONE;
            snprintf(c->why, sizeof c->why, "%s", *prog ? _("no model here") : _("not installed"));
        } else if (kind == TOOL_KIND_PICTURES)
            check_picture(&t, c);
        else if (kind == TOOL_KIND_LISTEN)
            check_listen(&t, c);
        else if (kind == TOOL_KIND_VOICE)
            check_voice(&t, c);
        else if (kind == TOOL_KIND_SEARCH)
            check_search(&t, c);
    }
    c->secs = (int) (time(NULL) - began);
    c->done = 1;
    keep(c);
}

static void say(const AiCheck *c)
{
    char line[400];
    aicheck_line(c, line, sizeof line);
    printf("%-28s %-40.40s %s\n", c->id, c->what, line);
    if (*c->picture)
        printf("%-28s %s\n", "", c->picture);
    if (*c->log)
        printf("%-28s %s\n", "", c->log);
    fflush(stdout);
}

int aicheck_models(char (*ids)[128], char (*names)[200], int *kinds, int max)
{
    static Launcher l[256];
    static Tool t[TOOL_MAX];
    int nl = llama_launchers_load(l, 256), nt = tools_load(t, TOOL_MAX), n = 0;
    for (int i = 0; i < nl && n < max; i++)
        if (l[i].present && !*l[i].host) {
            aicheck_chat_id(l[i].id, ids[n], 128);
            snprintf(names[n], 200, "%.199s", l[i].name);
            kinds[n++] = 0;
        }
    for (int i = 0; i < nt && n < max; i++) {
        int k = tool_kind(t[i].id);
        if (t[i].built && !*t[i].remote && (k == TOOL_KIND_PICTURES || k == TOOL_KIND_LISTEN || k == TOOL_KIND_VOICE)) {
            snprintf(ids[n], 128, "%.127s", t[i].id);
            snprintf(names[n], 200, "%.199s", t[i].title);
            kinds[n++] = k;
        }
    }
    return n;
}

int aicheck_main(int argc, char **argv)
{
    static char ids[MAX_CHECKS][128], names[MAX_CHECKS][200];
    static int kinds[MAX_CHECKS];
    int n = 0, models = 0, with_servers = 1, bad = 0;
    for (int i = 0; i < argc; i++)
        if (!strcmp(argv[i], "--models"))
            models = 1, with_servers = 0;
        else if (!strcmp(argv[i], "--all"))
            models = 1;
        else if (n < MAX_CHECKS)
            snprintf(ids[n++], sizeof ids[0], "%.127s", argv[i]);
    if (!n && with_servers) {
        const char *servers[] = { AICHECK_LLAMA, AICHECK_SD, AICHECK_WHISPER, AICHECK_VOICE, AICHECK_SEARCH };
        for (size_t i = 0; i < sizeof servers / sizeof *servers; i++)
            snprintf(ids[n++], sizeof ids[0], "%.127s", servers[i]);
    }
    if (models && n < MAX_CHECKS)       /* every model of this machine */
        n += aicheck_models(ids + n, names + n, kinds + n, MAX_CHECKS - n);
    HAD = running_launcher(&RAN);
    for (int i = 0; i < n; i++) {
        AiCheck c;
        check_one(ids[i], &c);
        say(&c);
        bad += c.result != AICHECK_OK && c.result != AICHECK_NONE;
    }
    Launcher after;
    if (stop_all_here() && HAD && !running_launcher(&after)) {     /* the one that ran, again */
        char msg[600];
        remote_local_start(RAN.id, 1, msg, sizeof msg);
    }
    now_checking(NULL);
    return bad ? 1 : 0;
}
