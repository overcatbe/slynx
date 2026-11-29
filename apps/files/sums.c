/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Checksums… (right click on a file), as millerX has them: MD5, SHA-1 and SHA-256 in one read, in a
 * thread of its own (a big ISO takes a while: the window shows how far it got), a Copy button each,
 * and a field to paste the checksum a download page gives: it says which one it matches, or none.
 * Spaces, a file name after it (what sha256sum prints) and upper case don't matter. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <X11/keysym.h>
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define N_SUMS 3
static const char *const NAMES[N_SUMS] = { "MD5", "SHA-1", "SHA-256" };

typedef struct {
    int refs;                       /* the window and the thread: freed when both are done */
    int stop;                       /* the window closed: the thread stops reading */
    int done;                       /* 1 read, -1 failed (set by the thread, last) */
    long long size, read;
    char path[PATH_MAX];
    char hex[N_SUMS][130];
    SxApp *app;
    SxWindow *win;
    SxWidget *title, *label[N_SUMS], *value[N_SUMS], *copy[N_SUMS], *progress, *cmp_label, *entry, *verdict, *close;
    int timer;
} Sums;

static void unref(Sums *s)
{
    if (__atomic_sub_fetch(&s->refs, 1, __ATOMIC_ACQ_REL) == 0)
        free(s);
}

static void *work(void *data)
{
    Sums *s = data;
    const EVP_MD *md[N_SUMS] = { EVP_md5(), EVP_sha1(), EVP_sha256() };
    EVP_MD_CTX *ctx[N_SUMS];
    for (int i = 0; i < N_SUMS; i++) {
        ctx[i] = EVP_MD_CTX_new();
        EVP_DigestInit_ex(ctx[i], md[i], NULL);
    }
    int fd = open(s->path, O_RDONLY | O_CLOEXEC), ok = fd >= 0;
    size_t cap = 1 << 20;
    unsigned char *buf = malloc(cap);
    ssize_t k = 0;
    while (ok && buf && !__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE) && (k = read(fd, buf, cap)) > 0) {
        for (int i = 0; i < N_SUMS; i++)
            EVP_DigestUpdate(ctx[i], buf, (size_t) k);
        __atomic_add_fetch(&s->read, k, __ATOMIC_RELAXED);
    }
    ok = ok && buf && k == 0 && !__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE);
    for (int i = 0; i < N_SUMS; i++) {
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned n = 0;
        EVP_DigestFinal_ex(ctx[i], out, &n);
        for (unsigned b = 0; ok && b < n; b++)
            snprintf(s->hex[i] + 2 * b, 3, "%02x", out[b]);
        EVP_MD_CTX_free(ctx[i]);
    }
    free(buf);
    if (fd >= 0)
        close(fd);
    __atomic_store_n(&s->done, ok ? 1 : -1, __ATOMIC_RELEASE);
    unref(s);
    return NULL;
}

/* the pasted one against ours */
static void compare(Sums *s)
{
    const char *t = sx_entry_get(s->entry);
    char want[200];
    size_t k = 0;
    while (*t == ' ' || *t == '\t')
        t++;
    for (; *t && !isspace((unsigned char) *t) && k + 1 < sizeof want; t++)
        want[k++] = (char) tolower((unsigned char) *t);
    want[k] = 0;
    const char *say = "";
    char own[64];
    int done = __atomic_load_n(&s->done, __ATOMIC_ACQUIRE);
    if (*want && done == 1) {
        say = _("✗ matches none of them");
        for (int i = 0; i < N_SUMS; i++)
            if (!strcmp(want, s->hex[i])) {
                snprintf(own, sizeof own, _("✓ matches %s"), NAMES[i]);
                say = own;
            }
    } else if (*want) {
        say = _("… once the file is read");
    }
    sx_label_set(s->verdict, say);
}

static void typed(SxWidget *w, void *d)
{
    (void) w;
    compare(d);
}

static void copied(SxWidget *w, void *d)
{
    Sums *s = d;
    for (int i = 0; i < N_SUMS; i++)
        if (w == s->copy[i] && s->hex[i][0]) {
            sx_clip_set(s->app, s->hex[i], 0);
            char m[64];
            snprintf(m, sizeof m, _("%s copied."), NAMES[i]);
            sx_label_set(s->verdict, m);
        }
}

static void tick(SxApp *a, void *d)
{
    Sums *s = d;
    s->timer = 0;
    int done = __atomic_load_n(&s->done, __ATOMIC_ACQUIRE);
    if (!done) {
        char t[96];
        long long r = __atomic_load_n(&s->read, __ATOMIC_RELAXED);
        snprintf(t, sizeof t, _("Reading… %d %%"), s->size > 0 ? (int) (r * 100 / s->size) : 0);
        sx_label_set(s->progress, t);
        s->timer = sx_after(a, 150, tick, s);
        return;
    }
    sx_label_set(s->progress, done == 1 ? "" : _("The file couldn't be read."));
    for (int i = 0; i < N_SUMS; i++) {
        sx_label_set(s->value[i], done == 1 ? s->hex[i] : "—");
        sx_widget_disable(s->copy[i], done != 1);
    }
    compare(s);
    sx_window_relayout(s->win);
}

static void layout(SxWindow *w, void *d)
{
    Sums *s = d;
    if (!s->close)
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 16), ch = sx_control_height(a), gap = sx_px(a, 8), y = pad, lw = 0, cw, hh;
    sx_widget_size(s->title, &cw, &hh);
    sx_widget_place(s->title, pad, y, w->w - 2 * pad, hh);
    y += hh + gap;
    for (int i = 0; i < N_SUMS; i++) {
        sx_widget_size(s->label[i], &cw, &hh);
        lw = cw > lw ? cw : lw;
    }
    sx_widget_size(s->cmp_label, &cw, &hh);
    lw = cw > lw ? cw : lw;
    int bw, bh;
    sx_widget_size(s->copy[0], &bw, &bh);
    for (int i = 0; i < N_SUMS; i++) {
        sx_widget_size(s->label[i], &cw, &hh);
        sx_widget_place(s->label[i], pad, y + (ch - hh) / 2, cw, hh);
        sx_widget_place(s->value[i], pad + lw + gap, y + (ch - hh) / 2, w->w - 2 * pad - lw - 2 * gap - bw, hh);
        sx_widget_place(s->copy[i], w->w - pad - bw, y, bw, ch);
        y += ch + gap;
    }
    sx_widget_size(s->progress, &cw, &hh);
    sx_widget_place(s->progress, pad + lw + gap, y, w->w - 2 * pad - lw - gap, hh);
    y += hh + gap;
    sx_widget_size(s->cmp_label, &cw, &hh);
    sx_widget_place(s->cmp_label, pad, y + (ch - hh) / 2, cw, hh);
    sx_widget_place(s->entry, pad + lw + gap, y, w->w - 2 * pad - lw - gap, ch);
    y += ch + gap;
    sx_widget_size(s->verdict, &cw, &hh);
    sx_widget_place(s->verdict, pad + lw + gap, y, w->w - 2 * pad - lw - gap, hh);
    sx_widget_size(s->close, &cw, &hh);
    sx_widget_place(s->close, w->w - pad - cw, w->h - pad - ch, cw, ch);
}

static int key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) state; (void) d;
    if (ks == XK_Escape) {
        sx_window_close(w);
        return 1;
    }
    return 0;
}

static void on_close_btn(SxWidget *w, void *d)
{
    (void) w;
    sx_window_close(((Sums *) d)->win);
}

static void gone(SxWindow *w, void *d)
{
    (void) w;
    Sums *s = d;
    if (s->timer)
        sx_after_cancel(s->app, s->timer);
    __atomic_store_n(&s->stop, 1, __ATOMIC_RELEASE);
    unref(s);
}

void sums_open(SxApp *app, const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        files_message(_("Checksums are for files."));
        return;
    }
    Sums *s = calloc(1, sizeof *s);
    s->refs = 2;
    s->app = app;
    s->size = st.st_size;
    snprintf(s->path, sizeof s->path, "%s", path);
    const char *b = strrchr(path, '/');
    char title[NAME_MAX + 32];
    snprintf(title, sizeof title, _("Checksums: %s"), b ? b + 1 : path);
    s->win = sx_window_new(app, title, 960, 330, 560, 300, NULL, layout, s);   /* SHA-256 whole */
    XSetTransientForHint(app->dpy, s->win->win, files_window()->win);
    s->title = sx_label_new(s->win, b ? b + 1 : path, SX_LABEL_BOLD);
    for (int i = 0; i < N_SUMS; i++) {
        s->label[i] = sx_label_new(s->win, NAMES[i], SX_LABEL_NORMAL);
        s->value[i] = sx_label_new(s->win, "…", SX_LABEL_DIM);
        s->copy[i] = sx_button_new(s->win, _("Copy"), SX_BUTTON_NORMAL);
        sx_widget_disable(s->copy[i], 1);
        sx_widget_on_change(s->copy[i], copied, s);
    }
    s->progress = sx_label_new(s->win, _("Reading… 0 %"), SX_LABEL_DIM);
    s->cmp_label = sx_label_new(s->win, _("Compare"), SX_LABEL_NORMAL);
    s->entry = sx_entry_new(s->win, "", _("paste a checksum here"));
    sx_entry_live(s->entry, 1);
    sx_widget_on_change(s->entry, typed, s);
    s->verdict = sx_label_new(s->win, "", SX_LABEL_BOLD);
    s->close = sx_button_new(s->win, _("Close"), SX_BUTTON_ACCENT);
    sx_widget_on_change(s->close, on_close_btn, s);
    s->win->on_key = key;
    s->win->on_destroy = gone;
    sx_window_relayout(s->win);
    sx_window_focus(s->win, s->entry);
    pthread_t th;
    if (pthread_create(&th, NULL, work, s) == 0) {
        pthread_detach(th);
    } else {
        __atomic_store_n(&s->done, -1, __ATOMIC_RELEASE);
        unref(s);
    }
    s->timer = sx_after(app, 100, tick, s);
}
