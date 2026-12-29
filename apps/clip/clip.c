/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxclip: what you copied stays when the program you copied from closes.
 *
 * X has no clipboard store: the program that copied hands its text or picture to whoever pastes,
 * and when it's closed, the copy is gone. slynxclip, started with the session, watches who owns
 * CLIPBOARD (XFixes). When a program copies, slynxclip takes a copy at once (text, PNG pictures,
 * file lists); when that program goes away, slynxclip owns CLIPBOARD and hands out the same.
 * It is also the clipboard manager GTK programs ask when they close (CLIPBOARD_MANAGER).
 *
 * Kept in memory only, never on disk. A secret is never kept: what a password manager marks as
 * one (x-kde-passwordManagerHint: KeePassXC, slynxsys' Passwords) is left alone, and it goes when
 * its program goes, as it should.
 *
 * The history, off unless switched on (slynxsys → Programs → slynxbar → Widgets → Clipboard:
 * ~/.config/slynx/clip, history = yes, keep = 20): the last copied texts, in memory only; with
 * history-disk = yes also in ~/.local/state/slynx/clip-history (only you can read it), written at
 * every change and read at the start, so they're still there after a restart. Switched off, that
 * file goes at once. Their first words go onto our
 * window (_SLYNX_CLIP_HISTORY, newest first, one after another ending in a 0 byte), where
 * slynxcontrol shows them; it sends _SLYNX_CLIP_PICK with a number, and that text is copied again.
 * Switched off, the history is forgotten at once.
 *
 *   slynxclip      the keeper (one per display: a second one sees the first and ends) */
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xfixes.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_KEPT 8                      /* the forms kept of one copy */
#define WAIT_MS 2000                    /* an owner that doesn't answer: given up */

static Display *D;
static Window ROOT, WIN;
static Atom CLIPBOARD, MANAGER, TARGETS, MULTIPLE, TIMESTAMP, INCR, UTF8, TEXT, SAVE_TARGETS, SECRET, PROP, ATOM_PAIR;

/* the forms we keep, in this order of liking */
static const char *const WANT[] = { "UTF8_STRING", "text/plain;charset=utf-8", "image/png", "text/uri-list",
                                    "x-special/gnome-copied-files", "application/x-slynx-block" };
#define N_WANT (sizeof WANT / sizeof WANT[0])

typedef struct {
    Atom target, type;
    int format;
    unsigned char *data;
    size_t len;                         /* in bytes */
} Form;

static struct {
    Form f[MAX_KEPT];
    int n;
} KEPT, NEXT;                           /* what we hand out; what is being fetched */

/* the fetch of a new copy: its targets first, then each wanted form in turn */
static struct {
    int on;
    Atom want[N_WANT];
    int n_want, at;
    Time time;
    int incr;                           /* the current form comes in pieces */
    long long started;                  /* ms */
} FETCH;

/* big answers go in pieces (INCR) to who asked */
typedef struct {
    Window to;
    Atom prop, type;
    int format;
    const unsigned char *data;          /* KEPT's own: every Out is cancelled before KEPT is freed */
    size_t len, off;
    long long started;                  /* ms: with all 16 busy, the oldest goes */
} Out;
static Out OUTS[16];

static int OURS;                        /* we own CLIPBOARD now */
static Atom HISTORY, PICK, SETTINGS;

/* the history: copied texts, newest first, in memory only */
#define HIST_MAX 100
static struct {
    char *text[HIST_MAX];
    size_t len[HIST_MAX];
    int n;
} HIST;
static int DEBUG;                       /* SLYNXCLIP_DEBUG=1: what happens, on stderr */
#define SAY(...) do { if (DEBUG) fprintf(stderr, "slynxclip: " __VA_ARGS__); } while (0)

static void forms_free(Form *f, int *n)
{
    for (int i = 0; i < *n; i++) {
        if (f[i].data)
            explicit_bzero(f[i].data, f[i].len);    /* a copied text may be a secret */
        free(f[i].data);
    }
    memset(f, 0, sizeof(Form) * MAX_KEPT);
    *n = 0;
}

/* an answer in pieces given up: who asked hears nothing more from us */
static void out_cancel(Out *o)
{
    if (o->to)
        XSelectInput(D, o->to, NoEventMask);
    memset(o, 0, sizeof *o);
}

/* the kept copy goes: first every answer still in pieces, they point into it (security review:
 * a stalled big transfer went on sending freed memory, a later copy or the history) */
static void kept_free(void)
{
    for (int i = 0; i < 16; i++)
        if (OUTS[i].to)
            out_cancel(&OUTS[i]);
    forms_free(KEPT.f, &KEPT.n);
}

/* a window that went away while we answer it (or a made-up one) is no reason to end: said, and on */
static int x_error(Display *d, XErrorEvent *e)
{
    (void) d;
    if (DEBUG)
        fprintf(stderr, "slynxclip: X error %d (request %d)\n", e->error_code, e->request_code);
    return 0;
}

static size_t chunk_size(void)          /* what fits in one property change, with room */
{
    long max = XExtendedMaxRequestSize(D);
    if (!max)
        max = XMaxRequestSize(D);
    size_t bytes = (size_t) max * 4;
    return bytes > 4096 ? bytes / 2 : 2048;
}

/* ---- the history ---- */
static int history_on(void)
{
    return sx_setting_bool("clip", "history", 0);
}

static void hist_drop(int i)
{
    explicit_bzero(HIST.text[i], HIST.len[i]);
    free(HIST.text[i]);
    memmove(&HIST.text[i], &HIST.text[i + 1], (size_t) (HIST.n - i - 1) * sizeof HIST.text[0]);
    memmove(&HIST.len[i], &HIST.len[i + 1], (size_t) (HIST.n - i - 1) * sizeof HIST.len[0]);
    HIST.n--;
}

/* its first words for slynxcontrol: one line, about 120 bytes, cut between characters */
static size_t preview(const char *t, size_t len, char *out, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < len && o + 4 < n && o < 120; i++) {
        char c = t[i];
        if (c == '\n' || c == '\t' || c == '\r')
            c = ' ';
        if (c == ' ' && o && out[o - 1] == ' ')
            continue;                   /* runs of space as one */
        out[o++] = c;
    }
    while (o && (out[o - 1] & 0xC0) == 0x80)    /* not half a character at the end */
        o--;
    if (o && (unsigned char) out[o - 1] >= 0xC0)
        o--;
    out[o++] = 0;
    return o;
}

static void hist_publish(void)
{
    if (!HIST.n) {
        XDeleteProperty(D, WIN, HISTORY);
        return;
    }
    char *all = malloc((size_t) HIST.n * 128 + 1);
    size_t len = 0;
    for (int i = 0; i < HIST.n; i++)
        len += preview(HIST.text[i], HIST.len[i], all + len, 128);
    XChangeProperty(D, WIN, HISTORY, UTF8, 8, PropModeReplace, (unsigned char *) all, (int) len);
    free(all);
}

/* ---- kept after a restart (history-disk): ~/.local/state/slynx/clip-history, only yours.
 * Each text: its length in bytes on a line, then the text, then a newline. ---- */
static int on_disk(void)
{
    return history_on() && sx_setting_bool("clip", "history-disk", 0);
}

static int disk_path(char *out, size_t n)
{
    const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    char dir[900];
    if (st && *st == '/')
        snprintf(dir, sizeof dir, "%s/slynx", st);
    else if (home && *home)
        snprintf(dir, sizeof dir, "%s/.local/state/slynx", home);
    else
        return 0;
    snprintf(out, n, "%s/clip-history", dir);
    return 1;
}

/* the history as it is now onto the disk, whole (beside, then over the old one); not wanted: away */
static void hist_save(void)
{
    char path[1000], tmp[1100];
    if (!disk_path(path, sizeof path))
        return;
    if (!on_disk()) {
        unlink(path);                   /* switched off: gone at once */
        return;
    }
    char dir[1000];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = 0;
    char *sl = strrchr(dir, '/');       /* ~/.local/state, then slynx in it */
    if (sl) {
        *sl = 0;
        mkdir(dir, 0700);
        *sl = '/';
    }
    mkdir(dir, 0700);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
        return;
    }
    for (int i = HIST.n - 1; i >= 0; i--) {    /* oldest first: read back, each goes to the front */
        fprintf(f, "%zu\n", HIST.len[i]);
        fwrite(HIST.text[i], 1, HIST.len[i], f);
        fputc('\n', f);
    }
    if (fclose(f) != 0 || rename(tmp, path) != 0)
        unlink(tmp);
}

/* switched off: forgotten at once; fewer to keep: the oldest go */
static void hist_check(void)
{
    int keep = history_on() ? sx_setting_int("clip", "keep", 20, 5, HIST_MAX) : 0;
    int was = HIST.n;
    while (HIST.n > keep)
        hist_drop(HIST.n - 1);
    if (HIST.n != was || !keep)
        hist_publish();
    hist_save();                        /* the file follows: fewer, or gone when switched off */
}

static void hist_add(const char *t, size_t len)
{
    if (!history_on() || !len || len > 256 * 1024)  /* very long texts aren't history */
        return;
    for (int i = 0; i < HIST.n; i++)    /* copied again: to the front */
        if (HIST.len[i] == len && !memcmp(HIST.text[i], t, len)) {
            hist_drop(i);
            break;
        }
    if (HIST.n == HIST_MAX)
        hist_drop(HIST.n - 1);
    memmove(&HIST.text[1], &HIST.text[0], (size_t) HIST.n * sizeof HIST.text[0]);
    memmove(&HIST.len[1], &HIST.len[0], (size_t) HIST.n * sizeof HIST.len[0]);
    HIST.text[0] = malloc(len);
    memcpy(HIST.text[0], t, len);
    HIST.len[0] = len;
    HIST.n++;
    hist_check();                       /* no more than it should keep (and onto the disk, if wanted) */
    hist_publish();
}

/* at the start: what was kept on the disk, oldest first, so the newest ends up in front */
static void hist_load(void)
{
    char path[1000];
    if (!on_disk() || !disk_path(path, sizeof path))
        return;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return;
    FILE *f = fdopen(fd, "r");
    if (!f) {
        close(fd);
        return;
    }
    char line[32];
    while (fgets(line, sizeof line, f)) {
        char *end;
        unsigned long len = strtoul(line, &end, 10);
        if (end == line || *end != '\n' || !len || len > 256 * 1024)
            break;                      /* not ours, or broken: what came so far stays */
        char *t = malloc(len);
        if (!t || fread(t, 1, len, f) != len || fgetc(f) != '\n') {
            free(t);
            break;
        }
        hist_add(t, len);
        explicit_bzero(t, len);
        free(t);
    }
    fclose(f);
}

/* ---- fetching a new copy ---- */
static void fetch_next(void);

/* asked under another name each time: with two copies right after each other, the answer about the first one came as
 * if it were about the second, & nothing was kept */
static void ask(Atom target)
{
    static unsigned turn;
    char name[24];
    snprintf(name, sizeof name, "SLYNXCLIP%u", turn++ % 16);
    PROP = XInternAtom(D, name, False);
    XDeleteProperty(D, WIN, PROP);
    XConvertSelection(D, CLIPBOARD, target, PROP, WIN, FETCH.time);
}

static void fetch_done(void)
{
    SAY("fetched, %d form(s)\n", NEXT.n);
    FETCH.on = 0;
    if (NEXT.n) {                       /* the new copy is the one to keep */
        kept_free();
        KEPT = NEXT;
        memset(&NEXT, 0, sizeof NEXT);
        for (int i = 0; i < KEPT.n; i++)
            if (KEPT.f[i].target == UTF8 && KEPT.f[i].format == 8)
                hist_add((const char *) KEPT.f[i].data, KEPT.f[i].len);
    } else {
        /* the new copy is empty, or nothing we keep: the old one goes, never handed out again
         * (a password manager clears the clipboard by copying ""; we brought the password back) */
        kept_free();
    }
}

static void fetch_start(Time t)
{
    forms_free(NEXT.f, &NEXT.n);
    memset(&FETCH, 0, sizeof FETCH);
    FETCH.on = 1;
    FETCH.time = t;
    FETCH.at = -1;                      /* -1: the targets */
    FETCH.started = sx_now_ms();
    ask(TARGETS);
}

static void fetch_next(void)
{
    FETCH.at++;
    if (FETCH.at >= FETCH.n_want) {
        fetch_done();
        return;
    }
    FETCH.incr = 0;
    FETCH.started = sx_now_ms();
    ask(FETCH.want[FETCH.at]);
}

/* the targets came: is it a secret; which of ours does it have */
static void got_targets(void)
{
    Atom type;
    int format;
    unsigned long n, left;
    unsigned char *got = NULL;
    FETCH.n_want = 0;
    if (XGetWindowProperty(D, WIN, PROP, 0, 1024, True, XA_ATOM, &type, &format, &n, &left, &got) == Success && got &&
        format == 32) {
        Atom *t = (Atom *) got;
        for (unsigned long i = 0; i < n; i++)
            if (t[i] == SECRET) {       /* a password: not ours to keep */
                XFree(got);
                FETCH.on = 0;
                forms_free(NEXT.f, &NEXT.n);
                kept_free();
                return;
            }
        for (size_t w = 0; w < N_WANT; w++) {
            Atom a = XInternAtom(D, WANT[w], False);
            for (unsigned long i = 0; i < n; i++)
                if (t[i] == a) {
                    FETCH.want[FETCH.n_want++] = a;
                    break;
                }
        }
    }
    if (got)
        XFree(got);
    if (!FETCH.n_want && n == 0) {      /* no TARGETS at all (an old program): ask for text */
        FETCH.want[FETCH.n_want++] = UTF8;
    }
    fetch_next();
}

static void keep_form(Atom type, int format, const unsigned char *data, size_t len)
{
    if (NEXT.n >= MAX_KEPT || !len)
        return;
    Form *f = &NEXT.f[NEXT.n++];
    f->target = FETCH.want[FETCH.at];
    f->type = type;
    f->format = format;
    f->data = malloc(len);
    memcpy(f->data, data, len);
    f->len = len;
}

/* one form arrived (whole, or the start of pieces) */
static void got_form(void)
{
    Atom type;
    int format;
    unsigned long n, left;
    unsigned char *got = NULL;
    if (XGetWindowProperty(D, WIN, PROP, 0, 0x7fffffff, True, AnyPropertyType, &type, &format, &n, &left, &got) !=
        Success) {
        fetch_next();
        return;
    }
    if (type == INCR) {                 /* in pieces: they come as PropertyNotify, an empty one ends it */
        FETCH.incr = 1;
        if (got)
            XFree(got);
        return;
    }
    if (got && n)
        keep_form(type, format, got, n * (format == 32 ? sizeof(long) : (size_t) (format / 8)));
    if (got)
        XFree(got);
    fetch_next();
}

/* a piece of an INCR answer */
static void got_piece(void)
{
    Atom type;
    int format;
    unsigned long n, left;
    unsigned char *got = NULL;
    if (XGetWindowProperty(D, WIN, PROP, 0, 0x7fffffff, True, AnyPropertyType, &type, &format, &n, &left, &got) !=
        Success)
        return;
    size_t bytes = n * (format == 32 ? sizeof(long) : (size_t) (format / 8));
    if (!bytes) {                       /* the end */
        if (got)
            XFree(got);
        FETCH.incr = 0;
        fetch_next();
        return;
    }
    /* add to the form being built (the last one, made on the first piece) */
    Form *f = NEXT.n && NEXT.f[NEXT.n - 1].target == FETCH.want[FETCH.at] ? &NEXT.f[NEXT.n - 1] : NULL;
    if (!f) {
        keep_form(type, format, got, bytes);
    } else if (f->len + bytes < 64u * 1024 * 1024) {    /* more than 64 MB: not kept further */
        f->data = realloc(f->data, f->len + bytes);
        memcpy(f->data + f->len, got, bytes);
        f->len += bytes;
    }
    if (got)
        XFree(got);
    FETCH.started = sx_now_ms();
}

/* ---- handing out ---- */
static Form *kept(Atom target)
{
    for (int i = 0; i < KEPT.n; i++)
        if (KEPT.f[i].target == target)
            return &KEPT.f[i];
    if (target == XA_STRING || target == TEXT || target == XInternAtom(D, "text/plain", False))
        for (int i = 0; i < KEPT.n; i++)            /* plain text asked for: our UTF-8 will do */
            if (KEPT.f[i].target == UTF8)
                return &KEPT.f[i];
    return NULL;
}

static int send_form(Window to, Atom prop, Form *f)
{
    size_t chunk = chunk_size();
    if (f->len <= chunk) {
        int units = (int) (f->format == 32 ? f->len / sizeof(long) : f->len / (size_t) (f->format / 8));
        XChangeProperty(D, to, prop, f->type, f->format, PropModeReplace, f->data, units);
        return 1;
    }
    int oldest = 0;                     /* all 16 busy (someone stopped reading): the oldest goes */
    for (int i = 1; i < 16; i++)
        if (OUTS[i].to && OUTS[i].started < OUTS[oldest].started)
            oldest = i;
    int all_busy = 1;
    for (int i = 0; i < 16; i++)
        all_busy &= OUTS[i].to != 0;
    if (all_busy)
        out_cancel(&OUTS[oldest]);
    for (int i = 0; i < 16; i++)        /* too big for one go: INCR */
        if (!OUTS[i].to) {
            OUTS[i] = (Out) { to, prop, f->type, f->format, f->data, f->len, 0, sx_now_ms() };
            XSelectInput(D, to, PropertyChangeMask);
            long size = (long) f->len;
            XChangeProperty(D, to, prop, INCR, 32, PropModeReplace, (unsigned char *) &size, 1);
            return 1;
        }
    return 0;
}

static void send_piece(Out *o)
{
    size_t chunk = chunk_size(), left = o->len - o->off, k = left < chunk ? left : chunk;
    int unit = o->format == 32 ? (int) sizeof(long) : o->format / 8;
    XChangeProperty(D, o->to, o->prop, o->type, o->format, PropModeReplace, o->data + o->off, (int) (k / (size_t) unit));
    o->off += k;
    if (!k) {                           /* the empty piece went: done */
        XSelectInput(D, o->to, NoEventMask);
        memset(o, 0, sizeof *o);
    }
}

static void answer(XSelectionRequestEvent *rq)
{
    XSelectionEvent out = { .type = SelectionNotify, .display = D, .requestor = rq->requestor,
                            .selection = rq->selection, .target = rq->target, .time = rq->time, .property = None };
    Atom prop = rq->property ? rq->property : rq->target;
    if (rq->selection == MANAGER) {     /* a GTK program closing: "save the clipboard" */
        if (rq->target == SAVE_TARGETS || rq->target == TARGETS) {
            XChangeProperty(D, rq->requestor, prop, XA_ATOM, 32, PropModeReplace, NULL, 0);
            out.property = prop;        /* we have it already: it took a copy when it was copied */
        }
    } else if (rq->selection == CLIPBOARD && OURS) {
        if (rq->target == TARGETS) {
            Atom list[MAX_KEPT + 6];
            int n = 0;
            list[n++] = TARGETS;
            list[n++] = TIMESTAMP;
            for (int i = 0; i < KEPT.n; i++) {
                list[n++] = KEPT.f[i].target;
                if (KEPT.f[i].target == UTF8)
                    list[n++] = XA_STRING, list[n++] = TEXT;
            }
            XChangeProperty(D, rq->requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char *) list, n);
            out.property = prop;
        } else if (rq->target == TIMESTAMP) {
            long t = (long) CurrentTime;
            XChangeProperty(D, rq->requestor, prop, XA_INTEGER, 32, PropModeReplace, (unsigned char *) &t, 1);
            out.property = prop;
        } else {
            Form *f = kept(rq->target);
            if (f && send_form(rq->requestor, prop, f))
                out.property = prop;
        }
    }
    XSendEvent(D, rq->requestor, False, NoEventMask, (XEvent *) &out);
}

/* the owner is gone: what it copied is ours to hand out now */
static void take_over(void)
{
    SAY("owner gone: kept %d form(s), fetching %d\n", KEPT.n, FETCH.on);
    if (!KEPT.n || FETCH.on)
        return;
    XSetSelectionOwner(D, CLIPBOARD, WIN, CurrentTime);
    OURS = XGetSelectionOwner(D, CLIPBOARD) == WIN;
}

/* slynxcontrol picked a text of the history: it's the clipboard again, ours to hand out */
static void pick(int i)
{
    if (i < 0 || i >= HIST.n)
        return;
    kept_free();
    KEPT.f[0] = (Form) { UTF8, UTF8, 8, malloc(HIST.len[i]), HIST.len[i] };
    memcpy(KEPT.f[0].data, HIST.text[i], HIST.len[i]);
    KEPT.n = 1;
    FETCH.on = 0;
    XSetSelectionOwner(D, CLIPBOARD, WIN, CurrentTime);
    OURS = XGetSelectionOwner(D, CLIPBOARD) == WIN;
    hist_add((const char *) KEPT.f[0].data, KEPT.f[0].len);  /* to the front (from our copy: hist_add
                                                             * frees the history's own one first) */
}

/* ---- the loop ---- */
int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxclip"))
        return 0;
    (void) argv;
    if (argc > 1) {
        printf("usage: slynxclip\n  keeps what you copied when the program you copied from closes\n");
        return 0;
    }
    sx_crash_log();
    DEBUG = getenv("SLYNXCLIP_DEBUG") != NULL;
    D = XOpenDisplay(NULL);
    XSetErrorHandler(x_error);          /* Xlib's own ends the program at the first BadWindow */
    if (!D) {
        fprintf(stderr, "slynxclip: no display\n");
        return 1;
    }
    ROOT = DefaultRootWindow(D);
    CLIPBOARD = XInternAtom(D, "CLIPBOARD", False);
    MANAGER = XInternAtom(D, "CLIPBOARD_MANAGER", False);
    TARGETS = XInternAtom(D, "TARGETS", False);
    MULTIPLE = XInternAtom(D, "MULTIPLE", False);
    TIMESTAMP = XInternAtom(D, "TIMESTAMP", False);
    INCR = XInternAtom(D, "INCR", False);
    UTF8 = XInternAtom(D, "UTF8_STRING", False);
    TEXT = XInternAtom(D, "TEXT", False);
    SAVE_TARGETS = XInternAtom(D, "SAVE_TARGETS", False);
    SECRET = XInternAtom(D, "x-kde-passwordManagerHint", False);
    ATOM_PAIR = XInternAtom(D, "ATOM_PAIR", False);
    HISTORY = XInternAtom(D, "_SLYNX_CLIP_HISTORY", False);
    PICK = XInternAtom(D, "_SLYNX_CLIP_PICK", False);
    SETTINGS = XInternAtom(D, "_SLYNX_SETTINGS", False);
    (void) MULTIPLE;
    (void) ATOM_PAIR;
    if (XGetSelectionOwner(D, MANAGER) != None) {
        fprintf(stderr, "slynxclip: a clipboard manager runs already\n");
        return 0;
    }
    int ev_base, err_base;
    if (!XFixesQueryExtension(D, &ev_base, &err_base)) {
        fprintf(stderr, "slynxclip: the X server has no XFixes\n");
        return 1;
    }
    WIN = XCreateSimpleWindow(D, ROOT, -10, -10, 1, 1, 0, 0, 0);
    XSelectInput(D, WIN, PropertyChangeMask);
    XStoreName(D, WIN, "slynxclip");
    XSetSelectionOwner(D, MANAGER, WIN, CurrentTime);
    XSelectInput(D, ROOT, PropertyChangeMask);  /* slynxsys saying our settings changed */
    XFixesSelectSelectionInput(D, ROOT, CLIPBOARD, XFixesSetSelectionOwnerNotifyMask |
                               XFixesSelectionWindowDestroyNotifyMask | XFixesSelectionClientCloseNotifyMask);
    hist_load();                        /* kept from before (if wanted) */
    /* what is there already when we start */
    if (XGetSelectionOwner(D, CLIPBOARD) != None)
        fetch_start(CurrentTime);
    XFlush(D);
    int fd = ConnectionNumber(D);
    for (;;) {
        while (!XPending(D)) {          /* wait, but not forever for an owner that doesn't answer */
            fd_set r;
            FD_ZERO(&r);
            FD_SET(fd, &r);
            struct timeval tv = { 0, 500000 };
            int got = select(fd + 1, &r, NULL, NULL, &tv);
            if (got < 0 && errno != EINTR)
                return 1;
            if (FETCH.on && sx_now_ms() - FETCH.started > WAIT_MS) {
                if (FETCH.at < 0)
                    FETCH.on = 0;       /* no answer to TARGETS: leave what we have */
                else
                    fetch_next();       /* this form: skipped */
                XFlush(D);
            }
            if (got > 0)
                break;
        }
        XEvent ev;
        XNextEvent(D, &ev);
        if (ev.type == ev_base + XFixesSelectionNotify) {
            XFixesSelectionNotifyEvent *s = (XFixesSelectionNotifyEvent *) &ev;
            if (s->selection != CLIPBOARD)
                continue;
            SAY("XFixes subtype %d owner 0x%lx\n", s->subtype, s->owner);
            if (s->subtype == XFixesSetSelectionOwnerNotify) {
                if (s->owner != WIN && s->owner != None) {
                    OURS = 0;
                    fetch_start(s->selection_timestamp);    /* a new copy: take it now */
                }
            } else {                    /* the owner closed or went away */
                take_over();
            }
        } else if (ev.type == SelectionNotify && ev.xselection.requestor == WIN) {
            SAY("answer for %s: %s\n", XGetAtomName(D, ev.xselection.target), ev.xselection.property ? "yes" : "none");
            Atom came = ev.xselection.property, asked = FETCH.at < 0 ? TARGETS : FETCH.want[FETCH.at];
            if (!FETCH.on || (came ? came != PROP : ev.xselection.target != asked || ev.xselection.time != FETCH.time)) {
                if (came)               /* an answer to an earlier question */
                    XDeleteProperty(D, WIN, came);
                continue;
            }
            if (came == None) {
                if (FETCH.at < 0)
                    FETCH.on = 0;
                else
                    fetch_next();
            } else if (FETCH.at < 0) {
                got_targets();
            } else {
                got_form();
            }
        } else if (ev.type == ClientMessage && ev.xclient.message_type == PICK) {
            pick((int) ev.xclient.data.l[0]);
        } else if (ev.type == PropertyNotify && ev.xproperty.window == ROOT) {
            if (ev.xproperty.atom == SETTINGS)
                hist_check();           /* switched off: forgotten now */
        } else if (ev.type == PropertyNotify) {
            if (ev.xproperty.window == WIN && ev.xproperty.atom == PROP && ev.xproperty.state == PropertyNewValue &&
                FETCH.on && FETCH.incr) {
                got_piece();
            } else if (ev.xproperty.state == PropertyDelete) {
                for (int i = 0; i < 16; i++)
                    if (OUTS[i].to == ev.xproperty.window && OUTS[i].prop == ev.xproperty.atom)
                        send_piece(&OUTS[i]);
            }
        } else if (ev.type == SelectionRequest) {
            SAY("asked for %s\n", XGetAtomName(D, ev.xselectionrequest.target));
            answer(&ev.xselectionrequest);
        } else if (ev.type == SelectionClear) {
            if (ev.xselectionclear.selection == CLIPBOARD)
                OURS = 0;               /* someone copied: XFixes tells us, we fetch it */
            else if (ev.xselectionclear.selection == MANAGER)
                return 0;               /* another clipboard manager took over */
        }
        XFlush(D);
    }
}
