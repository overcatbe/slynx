/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Talking instead of typing: hold the microphone, talk, let go; the words come back as text for the
 * message field. The speech server is a slynxsys tool (AI → Listen: whisper.cpp's whisper-server,
 * tool "whisper"), started when needed, here or on another machine (through the tunnel, as the
 * voice and the pictures). While held, pw-record (else arecord) records 16 kHz mono WAV, what
 * whisper-server takes as it is; on letting go it's sent to its /inference (multipart, JSON back:
 * {"text": …}). The recording is a file in the cache, overwritten each time; nothing else is kept. */
#define _GNU_SOURCE
#include "listen.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/remote.h"
#include "json.h"
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


/* slynxsys's Defaults (Listen), else Auto: a running one here, else the first here, else another
 * machine's (ai_helper) */
static int find_listen(Tool *out)
{
    return ai_helper(TOOL_KIND_LISTEN, NULL, NULL, out);
}

static int answers(const char *base)
{
    char url[400];
    snprintf(url, sizeof url, "%s/", base);
    char *argv[] = { "curl", "-s", "-o", "/dev/null", "--max-time", "1", url, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0;
}

static int have(const char *prog)
{
    char *argv[] = { "sh", "-c", "command -v \"$0\" >/dev/null", (char *) prog, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0;
}

static struct {
    SxApp *app;
    ListenDone done;
    void *data;
    Tool tool;
    char base[300];                 /* the server's address, no / at the end */
    char wav[1100];
    pid_t rec;                      /* the recorder while held, 0 none */
    int ending;                     /* let go: waiting for the recorder, the server, the text */
    int waits;                      /* half seconds waited for the server */
} L;

static void finish(const char *text, const char *error)
{
    L.ending = 0;
    ListenDone done = L.done;
    L.done = NULL;
    if (done)
        done(text, error, L.data);
}

static void transcribed(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    unlink(L.wav);
    if (code != 0 || !out) {
        finish(NULL, _("The speech server didn't answer."));
        return;
    }
    SxJson *j = sx_json_parse(out, (size_t) -1, NULL);
    const char *text = sx_json_str(sx_json_get(j, "text"));
    const char *err = sx_json_str(sx_json_get(j, "error"));
    if (!text) {
        char m[400];
        snprintf(m, sizeof m, _("The speech server says: %.300s"), err ? err : out);
        sx_json_free(j);
        finish(NULL, m);
        return;
    }
    char *t = strdup(text);
    sx_json_free(j);
    if (!t) {
        finish(NULL, _("Out of memory."));
        return;
    }
    sx_trim(t);
    finish(*t ? t : NULL, *t ? NULL : _("Nothing heard."));
    free(t);
}

static void send_it(void)
{
    char url[400], file[1200];
    snprintf(url, sizeof url, "%s/inference", L.base);
    snprintf(file, sizeof file, "file=@%s", L.wav);
    char *argv[] = { "curl", "-s", "--max-time", "120", "-F", file, "-F", "temperature=0.0",
                     "-F", "response_format=json", url, NULL };
    remote_tool_used(&L.tool);
    if (sx_run_async(L.app, argv, NULL, NULL, SX_RUN_QUIET, transcribed, NULL) <= 0)
        finish(NULL, _("curl couldn't be started."));
}

/* the server was started on the first press: until it answers (a minute at most) */
static void wait_server(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    if (answers(L.base)) {
        send_it();
        return;
    }
    if (++L.waits > 120) {
        unlink(L.wav);
        finish(NULL, _("The speech server didn't start (slynxsys → AI → Listen)."));
        return;
    }
    sx_after(L.app, 500, wait_server, NULL);
}

static void recorded(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) code;
    (void) out;
    (void) data;
    L.rec = 0;
    if (!L.ending)                  /* it ended by itself while held (no microphone …) */
        L.ending = 1;
    struct stat st;
    if (stat(L.wav, &st) != 0 || st.st_size < 44 + 16000) {   /* under half a second: nothing said */
        unlink(L.wav);
        finish(NULL, _("Too short: hold it while you talk."));
        return;
    }
    L.waits = 0;
    wait_server(NULL, NULL);
}

/* the speech server and the recording's file: 0 busy or none (msg says) */
static int setup(SxApp *app, ListenDone done, void *data, char *msg, int len)
{
    if (L.rec || L.ending) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    if (!find_listen(&L.tool)) {
        snprintf(msg, (size_t) len, "%s", _("No speech server (slynxsys → AI → Listen)."));
        return 0;
    }
    L.app = app;
    L.done = done;
    L.data = data;
    snprintf(L.base, sizeof L.base, "%s%s", strstr(L.tool.address, "://") ? "" : "http://", L.tool.address);
    size_t bl = strlen(L.base);
    while (bl && L.base[bl - 1] == '/')
        L.base[--bl] = 0;
    char dir[1024];
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (c && *c == '/')
        snprintf(dir, sizeof dir, "%s/aicovesx", c);
    else
        snprintf(dir, sizeof dir, "%s/.cache/aicovesx", home ? home : "");
    sx_mkdirs(dir, 0700);
    snprintf(L.wav, sizeof L.wav, "%s/listen.wav", dir);
    unlink(L.wav);
    L.ending = 0;
    return 1;
}

/* the server, started when it isn't running (it has a while to come up) */
static void server_up(void)
{
    remote_tool_used(&L.tool);
    if (!answers(L.base)) {
        static Tool all[TOOL_MAX];
        int na = tools_load(all, TOOL_MAX);
        char m[300];
        tool_start(all, na, &L.tool, m, sizeof m);
    }
}

int listen_begin(SxApp *app, ListenDone done, void *data, char *msg, int len)
{
    if (!setup(app, done, data, msg, len))
        return 0;
    L.rec = rec_start(app, L.wav, 16000, recorded, NULL, msg, len);
    if (L.rec <= 0) {
        L.rec = 0;
        return 0;
    }
    server_up();                        /* meanwhile, so it's there when you let go */
    return 1;
}

int listen_file(SxApp *app, const char *path, ListenDone done, void *data, char *msg, int len)
{
    if (!setup(app, done, data, msg, len))
        return 0;
    char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", (char *) path, "-t", "30", "-ac", "1", "-ar", "16000",
                     "-c:a", "pcm_s16le", L.wav, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0) {
        unlink(L.wav);
        snprintf(msg, (size_t) len, "%s", _("ffmpeg couldn't read it."));
        return 0;
    }
    L.ending = 1;
    L.waits = 0;
    server_up();
    wait_server(NULL, NULL);
    return 1;
}

/* ---- recording (the microphone here, Voices' Record) ---- */
pid_t rec_start(SxApp *app, const char *wav, int rate, SxRunDone ended, void *data, char *msg, int len)
{
    char r[16], file[1400];
    snprintf(r, sizeof r, "%d", rate);
    snprintf(file, sizeof file, "%s", wav);
    char *pw[] = { "pw-record", "--rate", r, "--channels", "1", "--format", "s16", file, NULL };
    char *ar[] = { "arecord", "-q", "-f", "S16_LE", "-r", r, "-c", "1", "-t", "wav", file, NULL };
    char **argv = have("pw-record") ? pw : have("arecord") ? ar : NULL;
    if (!argv) {
        snprintf(msg, (size_t) len, "%s", _("Nothing to record with: pw-record or arecord."));
        return 0;
    }
    unlink(file);
    pid_t pid = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, ended, data);
    if (pid <= 0) {
        snprintf(msg, (size_t) len, "%s", _("The recording didn't start."));
        return 0;
    }
    return pid;
}

/* sx_run_async's pid is the small process that waits for the program: the recorder is its child.
 * The signal goes to the recorder itself, so it closes its file properly (SIGINT, as Ctrl+C would) */
static pid_t recorder(pid_t m)
{
    char path[64], buf[64] = "";
    snprintf(path, sizeof path, "/proc/%d/task/%d/children", (int) m, (int) m);
    FILE *f = fopen(path, "re");
    if (f) {
        if (!fgets(buf, sizeof buf, f))
            *buf = 0;
        fclose(f);
    }
    return (pid_t) atoi(buf);
}

typedef struct {
    SxApp *app;
    pid_t rec;
    int round;
} Nudge;

static void nudge(SxApp *app, void *data)
{
    (void) app;
    Nudge *n = data;
    if (kill(n->rec, 0) != 0) {     /* it ended: its ended() has it */
        free(n);
        return;
    }
    pid_t r = recorder(n->rec);
    if (n->round++ == 0) {          /* SIGINT ignored (started from a script): SIGTERM closes it too */
        if (r > 0)
            kill(r, SIGTERM);
        sx_after(n->app, 1500, nudge, n);
    } else {
        kill(-n->rec, SIGKILL);     /* it hangs: it and its waiter go */
        free(n);
    }
}

void rec_stop(SxApp *app, pid_t rec)
{
    if (rec <= 0)
        return;
    pid_t r = recorder(rec);
    kill(r > 0 ? r : rec, SIGINT);  /* the recorder closes its file and ends: ended() goes on */
    Nudge *n = calloc(1, sizeof *n);
    if (!n)
        return;
    *n = (Nudge) { app, rec, 0 };
    sx_after(app, 1500, nudge, n);
}

void listen_end(void)
{
    if (!L.rec)
        return;
    L.ending = 1;
    rec_stop(L.app, L.rec);
}

int listen_busy(void) { return L.rec || L.ending; }
