/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "paint.h"
#include "../art/paint.h"
#include "tools.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FOLDER "aichatsx-pictures"
#define WAITING 4

typedef struct {
    ChatPersona who;
    char what[1200], from[64], rel[160];
} Job;

static SxApp *APP;
static void (*DONE)(const char *who, const char *file, const char *rel, const char *why);
static Job Q[WAITING + 1];
static int NQ, BUSY;
static pid_t PID;
static char DIR_[220], FETCH_FILE[400];

int paint_order(char *text, char *what, size_t n)
{
    *what = 0;
    const char *words = persona_words(text);
    if (words != text) {
        char *block = strndup(text, (size_t) (words - text));
        SxJson *j = block ? sx_json_parse(block, (size_t) -1, NULL) : NULL;
        const char *in = sx_json_str(sx_json_get(j, "action_input")), *p = sx_json_str(sx_json_get(j, "prompt"));
        SxJson *k = in ? sx_json_parse(in, (size_t) -1, NULL) : NULL;
        if (!p)
            p = sx_json_str(sx_json_get(k, "prompt"));
        if (p)
            snprintf(what, n, "%s", p);
        sx_json_free(k);
        sx_json_free(j);
        free(block);
        memmove(text, words, strlen(words) + 1);
    }
    for (char *l = text, *next; l && *l && !*what; l = next) {
        size_t k = strcspn(l, "\n");
        next = l[k] ? l + k + 1 : NULL;
        char *s = l + strspn(l, " \t*_>[(");
        if (strncasecmp(s, "picture", 7))
            continue;
        char *c = s + 7 + strspn(s + 7, " *_");
        if (*c != ':')
            continue;
        c += 1 + strspn(c + 1, " \t*_");
        size_t len = (size_t) (l + k - c);
        while (len && strchr(" \t*_])\r", c[len - 1]))
            len--;
        if (len)
            snprintf(what, n, "%.*s", (int) (len < n ? len : n - 1), c);
        memmove(l, l + k + (l[k] != 0), strlen(l + k + (l[k] != 0)) + 1);
        break;
    }
    for (char *s = what; *s; s++)
        if ((unsigned char) *s < ' ')
            *s = ' ';
    sx_trim(text);
    return *what != 0;
}

static int has_word(const char *text, const char *w)
{
    size_t n = strlen(w);
    for (const char *s = text; n && (s = strcasestr(s, w)); s += n)
        if ((s == text || !isalnum((unsigned char) s[-1])) && !isalnum((unsigned char) s[n]))
            return 1;
    return 0;
}

static int in_it(const ChatPersona *p, const char *what, const char *trigger)
{
    static const char *const W[] = { "you", "your", "yourself", "me", "myself", "my", "i", "he", "him", "his", "she", "her" };
    char first[64];
    snprintf(first, sizeof first, "%.*s", (int) strcspn(p->name, " "), p->name);
    for (size_t i = 0; i < sizeof W / sizeof *W; i++)
        if (has_word(what, W[i]))
            return 1;
    return has_word(what, first) || has_word(what, trigger);
}

static int find_picture_tool(Tool *out, char *addr, size_t an)
{
    Tool all[TOOL_MAX];
    int n = tools_load(all, TOOL_MAX);
    const char *pref = sx_setting_get("ai", "pictures");
    int pick = -1;
    for (int i = 0; i < n; i++) {
        if (tool_kind(all[i].id) != TOOL_KIND_PICTURES)
            continue;
        if (tool_state(&all[i]) == TOOL_RUNNING) {
            pick = i;
            if (pref && !strcmp(all[i].id, pref))
                break;
        }
    }
    if (pick < 0)
        return 0;
    *out = all[pick];
    snprintf(addr, an, "%s", *out->address ? out->address : "http://127.0.0.1:7860");
    size_t l = strlen(addr);
    while (l && addr[l - 1] == '/')
        addr[--l] = 0;
    return 1;
}

static void next_one(void);

static void fetch_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) out, (void) d;
    Job j = Q[0];
    struct stat st;
    memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
    BUSY = 0;
    PID = 0;
    if (!code && stat(FETCH_FILE, &st) == 0 && st.st_size > 100)
        DONE(j.who.name, FETCH_FILE, j.rel, NULL);
    else {
        unlink(FETCH_FILE);
        DONE(j.who.name, NULL, NULL, _("Could not fetch the picture from the other machine."));
    }
    next_one();
}

static void paint_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) d;
    Job j = Q[0];
    memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
    BUSY = 0;
    PID = 0;
    paint_puts_gone();
    char rel[160] = "", err[240] = "", full[420];
    if (!code && out && *out && paint_save(out, DIR_, rel, sizeof rel, err, sizeof err) == 0) {
        snprintf(full, sizeof full, "%s/%s", DIR_, rel);
        DONE(j.who.name, full, rel, NULL);
    } else {
        DONE(j.who.name, NULL, NULL, *err ? err : _("Picture server returned an error."));
    }
    next_one();
}

static void next_one(void)
{
    if (BUSY || !NQ)
        return;
    const Job *j = &Q[0];
    if (*j->from) {
        char far[360], pdir[260];
        snprintf(pdir, sizeof pdir, "%s/pictures", DIR_);
        mkdir(pdir, 0700);
        snprintf(FETCH_FILE, sizeof FETCH_FILE, "%s/%s", DIR_, j->rel);
        snprintf(far, sizeof far, "%s:/run/user/%u/" FOLDER "/%s", j->from, (unsigned) getuid(), j->rel);
        char *argv[] = { "scp", "-q", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", far, FETCH_FILE, NULL };
        BUSY = (PID = sx_run_async(APP, argv, NULL, NULL, SX_RUN_QUIET, fetch_done, NULL)) >= 0;
        if (!BUSY)
            NQ = 0;
        return;
    }
    Tool tool;
    char addr[256];
    if (!find_picture_tool(&tool, addr, sizeof addr)) {
        Job dropped = Q[0];
        memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
        DONE(dropped.who.name, NULL, NULL, _("No picture server is running (start one in slynxsys → AI → Pictures)."));
        next_one();
        return;
    }
    PaintAsk ask;
    paint_init(&ask);
    int wide = has_word(j->what, "wide") || has_word(j->what, "landscape");
    snprintf(ask.shape, sizeof ask.shape, "%s", wide ? "wide" : "portrait");
    snprintf(ask.desc, sizeof ask.desc, "%s", j->what);
    char home[PATH_MAX] = "", url[400];
    if (*j->who.id) {
        char lora[PATH_MAX] = "", trigger[128] = "", looks[600] = "";
        persona_picture(&j->who, lora, sizeof lora, trigger, sizeof trigger, looks, sizeof looks);
        if (in_it(&j->who, j->what, trigger)) {
            snprintf(ask.person, sizeof ask.person, "%s", looks);
            if (*lora) {
                snprintf(ask.lora[0].file, sizeof ask.lora[0].file, "%.*s", (int) (sizeof ask.lora[0].file - 1), lora);
                snprintf(ask.lora[0].trigger, sizeof ask.lora[0].trigger, "%s", trigger);
                ask.lora[0].strength = 1.0;
                ask.n_loras = 1;
            }
        }
        const char *h = getenv("HOME");
        snprintf(home, sizeof home, "%s/AIcoveSX/personas/%s", h ? h : "", j->who.id);
    }
    PaintPut put[PAINT_LORAS];
    int n_put = 0;
    char *body = paint_request(&ask, &tool, addr, home, PAINT_PLAIN, url, sizeof url, put, &n_put);
    if (!body) {
        Job dropped = Q[0];
        memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
        DONE(dropped.who.name, NULL, NULL, _("Could not prepare picture request."));
        next_one();
        return;
    }
    for (int i = 0; i < n_put; i++) {
        char *pa[8];
        paint_put_argv(&tool, &put[i], pa);
        if (pa[0])
            sx_run(pa, NULL, NULL, 0, NULL);
    }
    tool_used(&tool);
    char *argv[] = { "curl", "-sf", "--max-time", "300", "-H", "Content-Type: application/json",
                     "--data-binary", "@-", url, NULL };
    BUSY = (PID = sx_run_async(APP, argv, body, NULL, SX_RUN_QUIET, paint_done, NULL)) >= 0;
    free(body);
    if (!BUSY)
        NQ = 0;
}

int paint_ask(const ChatPersona *p, const char *what)
{
    if (NQ > WAITING || !*DIR_)
        return 0;
    Q[NQ] = (Job) { .who = *p };
    snprintf(Q[NQ++].what, sizeof Q->what, "%s", what);
    next_one();
    return 1;
}

static const char *pic_ext(const unsigned char *h, size_t n)
{
    if (n >= 8 && !memcmp(h, "\x89PNG\r\n\x1a\n", 8))
        return "png";
    if (n >= 3 && h[0] == 0xff && h[1] == 0xd8 && h[2] == 0xff)
        return "jpg";
    if (n >= 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4))
        return "webp";
    if (n >= 6 && (!memcmp(h, "GIF87a", 6) || !memcmp(h, "GIF89a", 6)))
        return "gif";
    if (n >= 2 && h[0] == 'B' && h[1] == 'M')
        return "bmp";
    return NULL;
}

int paint_attach(const char *src, char *full, size_t fn, char *rel, size_t rn, char *err, size_t en)
{
    if (!*DIR_) {
        snprintf(err, en, "%s", _("Picture folder is unavailable."));
        return -1;
    }
    struct stat st;
    if (!src || *src != '/' || stat(src, &st) != 0 || !S_ISREG(st.st_mode)) {
        snprintf(err, en, "%s", _("Image file not found."));
        return -1;
    }
    if (st.st_size <= 0 || st.st_size > 25 * 1024 * 1024) {
        snprintf(err, en, "%s", _("Image file must be between 1 byte and 25 MB."));
        return -1;
    }
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        snprintf(err, en, "%s", _("Cannot open image file."));
        return -1;
    }
    unsigned char hdr[16];
    ssize_t hn = read(in, hdr, sizeof hdr);
    const char *ext = hn > 0 ? pic_ext(hdr, (size_t) hn) : NULL;
    if (!ext) {
        close(in);
        snprintf(err, en, "%s", _("Not a supported image file (PNG, JPEG, WebP, GIF, BMP)."));
        return -1;
    }
    char pdir[260];
    snprintf(pdir, sizeof pdir, "%s/pictures", DIR_);
    mkdir(pdir, 0700);
    int out = -1;
    for (int tries = 0; tries < 16 && out < 0; tries++) {
        snprintf(rel, rn, "pictures/%ld-%08x.%s", (long) time(NULL), arc4random(), ext);
        if (snprintf(full, fn, "%s/%s", DIR_, rel) >= (int) fn)
            break;
        out = open(full, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    }
    if (out < 0) {
        close(in);
        snprintf(err, en, "%s", _("Cannot store image file."));
        return -1;
    }
    unsigned char buf[16384];
    int ok = 1;
    for (ssize_t left = hn, off = 0; left > 0 && ok;) {
        ssize_t w = write(out, hdr + off, (size_t) left);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            ok = 0;
        else
            off += w, left -= w;
    }
    while (ok) {
        ssize_t got = read(in, buf, sizeof buf);
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0) {
            ok = 0;
            break;
        }
        if (got == 0)
            break;
        for (ssize_t left = got, off = 0; left > 0 && ok;) {
            ssize_t w = write(out, buf + off, (size_t) left);
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0)
                ok = 0;
            else
                off += w, left -= w;
        }
    }
    close(in);
    if (close(out) != 0)
        ok = 0;
    if (!ok) {
        unlink(full);
        snprintf(err, en, "%s", _("Failed to copy image file."));
        return -1;
    }
    return 0;
}

static int safe_rel(const char *rel)
{
    if (!rel || strncmp(rel, "pictures/", 9) || strstr(rel, ".."))
        return 0;
    for (const char *p = rel + 9; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr("._-", *p))
            return 0;
    return rel[9] != 0;
}

void paint_fetch(const char *pc, const char *rel, const char *who)
{
    if (NQ > WAITING || !*DIR_ || !safe_rel(rel) || !pc || !*pc || *pc == '-' ||
        pc[strspn(pc, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")])
        return;
    Q[NQ] = (Job) { 0 };
    snprintf(Q[NQ].who.name, sizeof Q->who.name, "%s", who);
    snprintf(Q[NQ].from, sizeof Q->from, "%s", pc);
    snprintf(Q[NQ++].rel, sizeof Q->rel, "%s", rel);
    next_one();
}

static void sweep(void)
{
    char pdir[260], path[520];
    snprintf(pdir, sizeof pdir, "%s/pictures", DIR_);
    DIR *d = opendir(pdir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", pdir, e->d_name);
        unlink(path);
    }
    if (d)
        closedir(d);
    rmdir(pdir);
}

void paint_start(SxApp *app, void (*done)(const char *who, const char *file, const char *rel, const char *why))
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    APP = app;
    DONE = done;
    if (!run || *run != '/' || snprintf(DIR_, sizeof DIR_, "%s/" FOLDER, run) >= (int) sizeof DIR_) {
        *DIR_ = 0;
        return;
    }
    mkdir(DIR_, 0700);
    sweep();
}

void paint_stop(void)
{
    if (!*DIR_)
        return;
    if (PID > 0)
        kill(-PID, SIGTERM);
    sweep();
    rmdir(DIR_);
}
