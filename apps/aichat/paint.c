/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "paint.h"
#include "../art/paint.h"
#include "persona.h"
#include "llama.h"
#include "remote.h"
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
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FOLDER "aichatsx-pictures"
#define WAITING 4
#define FETCHES 12                  /* others' pictures on top of those: a message of the user brings up to 8 */

typedef struct {
    ChatPersona who;
    int room, ordered;
    char what[1200], from[64], rel[160];
} Job;

static SxApp *APP;
static void (*DONE)(int room, const char *who, const char *file, const char *rel, const char *why, int ordered);
static Job Q[WAITING + FETCHES];
static int NQ, BUSY, PAINTING;
static pid_t PID;
static char DIR_[220], FETCH_FILE[400];

int paint_order(char *text, char *what, size_t n, int called)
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
        while (called && *s == '@') {   /* "@name picture: …" */
            s += strcspn(s, " \t\n");
            s += strspn(s, " \t*_");
        }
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
        DONE(j.room, j.who.name, FETCH_FILE, NULL, NULL, 0);    /* no rel: not ours to announce */
    else {
        unlink(FETCH_FILE);
        DONE(j.room, j.who.name, NULL, NULL, N_("Could not fetch the picture from the other machine."), 0);
    }
    next_one();
}

/* ---- the picture server ----
 * The persona's own, else slynxsys's choice (AI → Defaults), as in AIcoveSX. An order of the user starts it, here or on
 * another machine; an agent's or a persona's own picture only takes one that runs. The picture waits as the first
 * in Q, others' pictures are still fetched meanwhile.
 * On this machine the chat model and it may not fit together, and each start stops the other: a persona's answer comes
 * first, then the server; from its start to the picture it's busy (tool_busy, as in AIcoveSX) and personas wait */
#define DEATHS 3
#define START_MAX 300                   /* s */
#define WAKE_EVERY 20
#define BUSY_EVERY 10
#define NOT_RUNNING N_("No picture server is running (start one in slynxsys → AI → Pictures).")
static struct {
    int on, picked;                     /* on: waited for; picked: it's ready for the first picture */
    int hold, busy;                     /* hold: not started yet, a persona is answering; busy: marked so */
    Tool tool;
    int later, told_busy, ticks, secs, deaths, lost;
} W;

static int (*TALKS)(int all);

void paint_after(int (*talks)(int all)) { TALKS = talks; }

int paint_has_room(void)
{
    return !*W.tool.remote && ((W.on && !W.hold) || W.picked || PAINTING) && !llama_running(NULL, 0);
}

static void mark(int on)
{
    if (W.busy != on)
        tool_busy(&W.tool, on);
    W.busy = on;
}

/* an answer on its way that the server's start would end, or the other way round. Not for ever: personas can call each other */
static int must_hold(int state)
{
    return !*W.tool.remote && (state != TOOL_RUNNING || !llama_running(NULL, 0)) && TALKS && TALKS(W.secs < START_MAX);
}

static int first_picture(void)
{
    int k = 0;
    while (k < NQ && *Q[k].from)
        k++;
    return k < NQ ? k : -1;
}

static void tell(const char *text)
{
    int k = first_picture();
    if (k >= 0)
        DONE(Q[k].room, Q[k].who.name, NULL, NULL, text, Q[k].ordered);
}

static void give_up(const char *why)
{
    int k = first_picture();
    mark(0);
    tell(why);
    W.on = W.picked = 0;
    if (k >= 0)
        memmove(Q + k, Q + k + 1, sizeof *Q * (size_t) (--NQ - k));
    next_one();
}

/* one of this machine's: a running one, else the first */
static int tool_here(Tool *out)
{
    static Tool all[TOOL_MAX];
    int n = tools_load(all, TOOL_MAX), pick = -1;
    for (int i = 0; i < n; i++) {
        if (tool_kind(all[i].id) != TOOL_KIND_PICTURES || !*all[i].address)
            continue;
        if (tool_state(&all[i]) == TOOL_RUNNING) {
            *out = all[i];
            return 1;
        }
        if (pick < 0)
            pick = i;
    }
    if (pick >= 0)
        *out = all[pick];
    return pick >= 0;
}

static void persona_dir(const ChatPersona *p, char *out, size_t n)
{
    const char *h = getenv("HOME");
    *out = 0;
    if (*p->id)
        snprintf(out, n, "%s/AIcoveSX/personas/%s", h ? h : "", p->id);
}

/* 1 on its way, 0 given up */
static int server_start(void)
{
    static Tool all[TOOL_MAX];
    char msg[300] = "", t[400];
    int remote = *W.tool.remote != 0, state = tool_state(&W.tool), ok = 1;
    if (state == TOOL_RUNNING)
        return 1;
    tool_was_busy = remote_unreachable = 0;
    mark(1);
    if (remote || state < TOOL_STARTING)
        ok = tool_start(all, tools_load(all, TOOL_MAX), &W.tool, msg, sizeof msg);
    for (char *p = msg; *p; p++)
        if (*p == '\n')
            *p = ' ';
    W.later = !ok && tool_was_busy;
    if (ok) {
        W.ticks = 0;
        if (remote)
            snprintf(t, sizeof t, _("Starting the picture server on %s …"), W.tool.remote);
        else
            snprintf(t, sizeof t, _("Starting the picture server …"));
        tell(t);
        return 1;
    }
    if (W.later) {
        if (!W.told_busy++) {
            snprintf(t, sizeof t, _("%s is busy with another picture, waiting …"), W.tool.remote);
            tell(remote ? t : msg);
        }
        return 1;
    }
    if (remote && remote_unreachable) {
        char host[64];
        snprintf(host, sizeof host, "%s", W.tool.remote);
        mark(0);
        if (tool_here(&W.tool)) {
            snprintf(t, sizeof t, _("%s can't be reached, painting here."), host);
            tell(t);
            return server_start();
        }
        snprintf(t, sizeof t, _("No picture: %s can't be reached."), host);
    } else {
        snprintf(t, sizeof t, *msg ? _("No picture: %s") : _(NOT_RUNNING), msg);
    }
    give_up(t);
    return 0;
}

static int server_died(void)
{
    if (++W.deaths < DEATHS)
        return server_start();
    char t[400];
    snprintf(t, sizeof t, _("No picture: the server stopped while starting, %d times."), DEATHS);
    give_up(t);
    return 0;
}

static void server_wait(SxApp *a, void *d);

/* what the machine there said to "start" */
static void server_woken(SxApp *a, int code, const char *out, void *d)
{
    (void) d;
    char said[300], t[400];
    if (!W.on)
        return;
    snprintf(said, sizeof said, "%s", out ? out : "");
    for (char *p = said; *p; p++)
        if (*p == '\n')
            *p = ' ';
    sx_trim(said);
    size_t l = strlen(said);
    if (code == 0) {
        W.lost = 0;
        if (l < 5 || strcmp(said + l - 5, "runs.")) {   /* it had ended, and starts anew */
            if (++W.deaths >= DEATHS) {
                server_died();
                return;
            }
            W.ticks = 0;
        }
    } else if (code == 75) {
        W.later = 1;
    } else if (code != 255 || ++W.lost > 1) {           /* once is the network */
        if (code == 255)
            snprintf(t, sizeof t, _("No picture: %s can't be reached."), W.tool.remote);
        else
            snprintf(t, sizeof t, *said ? _("No picture: %s") : _(NOT_RUNNING), said);
        give_up(t);
        return;
    }
    sx_after(a, 1000, server_wait, NULL);
}

/* once a second */
static void server_wait(SxApp *a, void *d)
{
    (void) d;
    if (!W.on)
        return;
    if (W.hold) {
        W.secs++;
        W.hold = must_hold(tool_state(&W.tool));
        if (W.hold || server_start())
            sx_after(a, 1000, server_wait, NULL);
        return;
    }
    if (tool_state(&W.tool) == TOOL_RUNNING) {
        W.on = 0;
        W.picked = 1;
        next_one();
        return;
    }
    W.secs++;
    if (W.later) {
        if (W.secs % BUSY_EVERY == 0 && !server_start())
            return;
    } else if (++W.ticks > START_MAX) {
        give_up(N_("No picture: the server didn't answer for 5 minutes."));
        return;
    } else {
        char host[64], line[900];
        int gone = tool_gone(&W.tool), wake = *W.tool.remote ? remote_wake(&W.tool, host, sizeof host, line, sizeof line) : -1;
        if (gone == 2 || wake == -2) {
            give_up(N_("No picture: the server was stopped."));
            return;
        }
        if (gone || wake == 0) {        /* its program ended, or the tunnel */
            if (!server_died())
                return;
        } else if (wake > 0 && W.ticks % WAKE_EVERY == 0) {
            char *argv[] = { "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", host, line, NULL };
            if (sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, server_woken, NULL) >= 0)
                return;                 /* goes on when it has answered */
        }
    }
    sx_after(a, 1000, server_wait, NULL);
}

/* 1: W.tool paints the first picture now; 0: waited for, or given up */
static int server_for(const Job *j)
{
    char dir[PATH_MAX], want[160] = "", host[160] = "", t[500];
    int ordered = j->ordered;
    memset(&W, 0, sizeof W);
    persona_dir(&j->who, dir, sizeof dir);
    persona_head(dir, "pictures-server", want, sizeof want);
    int have = ai_helper(TOOL_KIND_PICTURES, want, NULL, &W.tool);
    int state = have ? tool_state(&W.tool) : TOOL_UNKNOWN;
    if (state == TOOL_RUNNING && !(ordered && must_hold(state)))
        return 1;
    if (!ordered) {
        if (tool_here(&W.tool) && tool_state(&W.tool) == TOOL_RUNNING)
            return 1;
        give_up(NOT_RUNNING);
        return 0;
    }
    if (!have) {
        if (!*want)
            ai_server_choice(TOOL_KIND_PICTURES, want, sizeof want);
        snprintf(host, sizeof host, "%s", *want == '@' ? want + 1 : "");
        have = tool_here(&W.tool);
        if (*host && have)
            snprintf(t, sizeof t, _("%s can't be reached, painting here."), host);
        else if (*host)
            snprintf(t, sizeof t, _("No picture: %s can't be reached."), host);
        else
            snprintf(t, sizeof t, _("No picture server is installed (slynxsys → AI → Pictures)."));
        if (!have) {
            give_up(t);
            return 0;
        }
        if (*host)
            tell(t);
        state = tool_state(&W.tool);
        if (state == TOOL_RUNNING && !must_hold(state))
            return 1;
    }
    W.on = 1;
    W.hold = must_hold(state);
    if (W.hold || server_start())
        sx_after(APP, 1000, server_wait, NULL);
    return 0;
}

/* ---- the picture itself: its LoRAs to where the server takes them from, then the request ---- */
static struct {
    char *body, url[400];
    PaintPut put[PAINT_LORAS];
    int n_put, at_put;
} P;

static void paint_go(void);

static void paint_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) d;
    Job j = Q[0];
    memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
    BUSY = PAINTING = 0;
    PID = 0;
    free(P.body);
    P.body = NULL;
    mark(0);
    remote_tool_used(&W.tool);
    paint_puts_gone();
    char rel[160] = "", err[240] = "", full[420];
    if (!code && out && *out && paint_save(out, DIR_, rel, sizeof rel, err, sizeof err) == 0) {
        snprintf(full, sizeof full, "%s/%s", DIR_, rel);
        DONE(j.room, j.who.name, full, rel, NULL, j.ordered);
    } else {
        DONE(j.room, j.who.name, NULL, NULL, *err ? err : N_("Picture server returned an error."), j.ordered);
    }
    next_one();
}

static void put_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) out, (void) d;
    paint_go();
}

static void paint_go(void)
{
    while (P.at_put < P.n_put) {
        const PaintPut *p = &P.put[P.at_put++];
        char *argv[8];
        if (!*p->there)
            continue;
        paint_put_argv(&W.tool, p, argv);
        if ((PID = sx_run_async(APP, argv, NULL, NULL, SX_RUN_QUIET, put_done, NULL)) >= 0)
            return;
    }
    remote_tool_used(&W.tool);          /* its idle stop counts from here */
    char *argv[] = { "curl", "-sf", "--max-time", "300", "-H", "Content-Type: application/json",
                     "--data-binary", "@-", P.url, NULL };
    PID = sx_run_async(APP, argv, P.body, NULL, SX_RUN_QUIET, paint_done, NULL);
    if (PID < 0)
        paint_done(APP, 1, NULL, NULL);
}

static void next_one(void)
{
    if (BUSY || !NQ)
        return;
    if (W.on || W.picked) {             /* the first picture's server is on its way: only fetching goes on */
        int k = 0;
        while (W.on && k < NQ && !*Q[k].from)
            k++;
        if (k == NQ)
            return;
        Job f = Q[k];
        memmove(Q + 1, Q, sizeof *Q * (size_t) k);
        Q[0] = f;
    }
    const Job *j = &Q[0];
    if (*j->from) {
        char far[360], pdir[260];
        snprintf(pdir, sizeof pdir, "%s/pictures", DIR_);
        mkdir(pdir, 0700);
        snprintf(FETCH_FILE, sizeof FETCH_FILE, "%s/%s", DIR_, j->rel);
        snprintf(far, sizeof far, "%s:/run/user/%u/" FOLDER "/%s", j->from, (unsigned) getuid(), j->rel);
        char *argv[] = { "scp", "-q", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", far, FETCH_FILE, NULL };
        BUSY = (PID = sx_run_async(APP, argv, NULL, NULL, SX_RUN_QUIET, fetch_done, NULL)) >= 0;
        if (!BUSY) {
            memmove(Q, Q + 1, sizeof *Q * (size_t) --NQ);
            next_one();
        }
        return;
    }
    if (!W.picked && !server_for(j))
        return;
    W.picked = 0;
    PaintAsk ask;
    paint_init(&ask);
    int wide = has_word(j->what, "wide") || has_word(j->what, "landscape");
    snprintf(ask.shape, sizeof ask.shape, "%s", wide ? "wide" : "portrait");
    snprintf(ask.desc, sizeof ask.desc, "%s", j->what);
    char home[PATH_MAX];
    persona_dir(&j->who, home, sizeof home);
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
    }
    P.n_put = P.at_put = 0;
    P.body = paint_request(&ask, &W.tool, W.tool.address, home, PAINT_PLAIN, P.url, sizeof P.url, P.put, &P.n_put);
    if (!P.body) {
        give_up(N_("Could not prepare picture request."));
        return;
    }
    BUSY = PAINTING = 1;
    mark(1);                            /* never stopped to make room meanwhile */
    paint_go();
}

int paint_ask(const ChatPersona *p, int room, const char *what, int ordered)
{
    if (NQ > WAITING || !*DIR_)
        return 0;
    Q[NQ] = (Job) { .who = *p, .room = room, .ordered = ordered };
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

/* a picture paint_attach takes: by its first bytes, 25 MB at most */
int paint_takes(const char *path)
{
    struct stat st;
    unsigned char hdr[16];
    if (*path != '/' || stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 25 * 1024 * 1024)
        return 0;
    int in = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = in < 0 ? -1 : read(in, hdr, sizeof hdr);
    if (in >= 0)
        close(in);
    return n > 0 && pic_ext(hdr, (size_t) n) != NULL;
}

int paint_attach(const char *src, char *full, size_t fn, char *rel, size_t rn, char *err, size_t en)
{
    if (!*DIR_) {
        snprintf(err, en, "%s", "Picture folder is unavailable.");
        return -1;
    }
    struct stat st;
    if (!src || *src != '/' || stat(src, &st) != 0 || !S_ISREG(st.st_mode)) {
        snprintf(err, en, "%s", "Image file not found.");
        return -1;
    }
    if (st.st_size <= 0 || st.st_size > 25 * 1024 * 1024) {
        snprintf(err, en, "%s", "Image file must be between 1 byte and 25 MB.");
        return -1;
    }
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        snprintf(err, en, "%s", "Cannot open image file.");
        return -1;
    }
    unsigned char hdr[16];
    ssize_t hn = read(in, hdr, sizeof hdr);
    const char *ext = hn > 0 ? pic_ext(hdr, (size_t) hn) : NULL;
    if (!ext) {
        close(in);
        snprintf(err, en, "%s", "Not a supported image file (PNG, JPEG, WebP, GIF, BMP).");
        return -1;
    }
    char pdir[260];
    snprintf(pdir, sizeof pdir, "%s/pictures", DIR_);
    mkdir(pdir, 0700);
    int out = -1;
    for (int tries = 0; tries < 16 && out < 0; tries++) {
        unsigned r = 0;                         /* O_EXCL below: a name that's taken is tried anew */
        if (getrandom(&r, sizeof r, 0) != (ssize_t) sizeof r)
            r = (unsigned) getpid() + (unsigned) tries;
        snprintf(rel, rn, "pictures/%ld-%08x.%s", (long) time(NULL), r, ext);
        if (snprintf(full, fn, "%s/%s", DIR_, rel) >= (int) fn)
            break;
        out = open(full, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    }
    if (out < 0) {
        close(in);
        snprintf(err, en, "%s", "Cannot store image file.");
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
        snprintf(err, en, "%s", "Failed to copy image file.");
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

void paint_fetch(const char *pc, const char *rel, const char *who, int room)
{
    if (NQ >= WAITING + FETCHES || !*DIR_ || !safe_rel(rel) || !pc || !*pc || *pc == '-' ||
        pc[strspn(pc, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")])
        return;
    Q[NQ] = (Job) { .room = room };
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

static int CODE_KEY;
void paint_code(int key)
{
    CODE_KEY = key;
}

void paint_start(SxApp *app, void (*done)(int room, const char *who, const char *file, const char *rel, const char *why, int ordered))
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    APP = app;
    DONE = done;
    if (!run || *run != '/' || snprintf(DIR_, sizeof DIR_, "%s/" FOLDER, run) >= (int) sizeof DIR_) {
        *DIR_ = 0;
        return;
    }
    size_t k = strlen(DIR_);
    if (CODE_KEY)
        snprintf(DIR_ + k, sizeof DIR_ - k, "-%d", CODE_KEY);
    mkdir(DIR_, 0700);
    sweep();
}

void paint_stop(void)
{
    if (!*DIR_)
        return;
    if (PID > 0)
        kill(-PID, SIGTERM);
    mark(0);
    sweep();
    rmdir(DIR_);
}
