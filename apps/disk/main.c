/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxdisk: an image (an ISO, a .img) onto a USB stick or an SD card.
 *
 *   slynxdisk [IMAGE]      (millerSX: right click on an image → Write to USB stick…)
 *
 * The image, the stick (the plugged-in USB sticks and SD cards, as the root side allows them: never
 * a disk that holds the system or swap; the list follows what's plugged in), Write: a warning first,
 * the administrator's password (pkexec), then slynx-roothelper disk-write writes it, reads it back
 * and compares (apps/roothelper/disk.c). Its progress comes as lines on its stdout; Cancel sends it
 * "c". Formatting a stick: later.
 *
 * SLYNXDISK_TEST=1 SLYNXDISK_TEST_TARGET=FILE: FILE is offered as a stick and written without
 * pkexec (the root side's own test mode), for trying it out without a stick. */
#define _GNU_SOURCE
#include "slynx.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef LIBEXECDIR
#define LIBEXECDIR "/usr/local/libexec"
#endif
#define MAX_STICKS 16

typedef struct {
    char dev[PATH_MAX], label[320];
    long long size;
} Stick;

typedef struct {
    SxWidget base;
    double part;                            /* 0 … 1 */
} Bar;

static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *lab_img, *img, *b_choose, *lab_stick, *stick, *b_write, *b_cancel, *status;
    Bar *bar;
    Stick st[MAX_STICKS];
    int n;
    const char *names[MAX_STICKS + 1];
    pid_t pid;
    int out_fd, in_fd;
    char buf[2048];
    size_t bn;
    long long total;
    int phase;                              /* 0 nothing runs, 1 writing, 2 checking */
    int ended;                              /* "done" or "error:" came */
    int picking;
} D = { .out_fd = -1, .in_fd = -1 };

static void say(const char *t)
{
    sx_label_set(D.status, t);
    sx_window_relayout(D.win);
}

/* ---- the progress bar ---- */
static void bar_paint(SxWidget *w, SxCanvas *c)
{
    SxTheme *t = &D.a->theme;
    int r = sx_px(D.a, t->radius);
    sx_rrect(c, &t->surface, w->x, w->y, w->w, w->h, r);
    int fw = (int) (w->w * (D.bar->part < 0 ? 0 : D.bar->part > 1 ? 1 : D.bar->part));
    if (fw > 0)
        sx_rrect(c, &t->accent, w->x, w->y, fw, w->h, r);
}

static const SxClass BAR = { .name = "disk-bar", .paint = bar_paint };

/* ---- the sticks: as slynx-roothelper allows them (disk.c) ---- */
static int read_line(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    int ok = fgets(out, (int) n, f) != NULL;
    fclose(f);
    out[strcspn(out, "\n")] = 0;
    char *s = out;                          /* the model's padding away */
    while (*s == ' ')
        s++;
    memmove(out, s, strlen(s) + 1);
    for (size_t l = strlen(out); l && out[l - 1] == ' ';)
        out[--l] = 0;
    return ok;
}

static int whole_disk(const char *b)        /* sdb, mmcblk0: not a partition */
{
    if (!strncmp(b, "sd", 2) && b[2]) {
        for (const char *p = b + 2; *p; p++)
            if (!islower((unsigned char) *p))
                return 0;
        return 1;
    }
    if (!strncmp(b, "mmcblk", 6) && isdigit((unsigned char) b[6])) {
        for (const char *p = b + 6; *p; p++)
            if (!isdigit((unsigned char) *p))
                return 0;
        return 1;
    }
    return 0;
}

static int is_stick(const char *name)
{
    char p[300], real[PATH_MAX], v[64];
    snprintf(p, sizeof p, "/sys/block/%s", name);
    if (!realpath(p, real))
        return 0;
    if (!strncmp(name, "mmcblk", 6)) {      /* an SD card, never the computer's own eMMC */
        snprintf(p, sizeof p, "/sys/block/%s/device/type", name);
        return read_line(p, v, sizeof v) && !strcmp(v, "SD");
    }
    snprintf(p, sizeof p, "/sys/block/%s/removable", name);
    int removable = read_line(p, v, sizeof v) && !strcmp(v, "1");
    return removable || strstr(real, "/usb") != NULL;
}

static int holds_system(const char *name)  /* a part of it is /, /home … or swap */
{
    static const char *const SYSTEM[] = { "/", "/boot", "/boot/efi", "/efi", "/home", "/usr", "/var", NULL };
    char dev[300], line[1024];
    snprintf(dev, sizeof dev, "/dev/%s", name);
    size_t dl = strlen(dev);
    int bad = 0;
    FILE *f = fopen("/proc/swaps", "re");
    while (f && !bad && fgets(line, sizeof line, f))
        bad = !strncmp(line, dev, dl);
    if (f)
        fclose(f);
    f = fopen("/proc/self/mounts", "re");
    while (f && !bad && fgets(line, sizeof line, f)) {
        char src[PATH_MAX], mnt[PATH_MAX];
        if (sscanf(line, "%4095s %4095s", src, mnt) == 2 && !strncmp(src, dev, dl))
            for (int i = 0; SYSTEM[i]; i++)
                bad |= !strcmp(mnt, SYSTEM[i]);
    }
    if (f)
        fclose(f);
    return bad;
}

static void size_text(long long b, char *out, size_t n)
{
    if (b >= 1000000000LL)
        snprintf(out, n, "%.1f GB", b / 1e9);
    else
        snprintf(out, n, "%lld MB", b / 1000000);
}

static int list_sticks(Stick *out)
{
    int n = 0;
    const char *test = getenv("SLYNXDISK_TEST") ? getenv("SLYNXDISK_TEST_TARGET") : NULL;
    if (test && *test) {                    /* trying it out: a plain file as the stick */
        struct stat st;
        if (stat(test, &st) == 0 && S_ISREG(st.st_mode)) {
            snprintf(out[n].dev, sizeof out[n].dev, "%s", test);
            out[n].size = st.st_size;
            char sz[32];
            size_text(st.st_size, sz, sizeof sz);
            snprintf(out[n].label, sizeof out[n].label, "Test file, %s", sz);
            n++;
        }
        return n;
    }
    DIR *d = opendir("/sys/block");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_STICKS) {
        if (!whole_disk(e->d_name) || !is_stick(e->d_name) || holds_system(e->d_name))
            continue;
        char p[300], v[128], vendor[64] = "", model[128] = "";
        snprintf(p, sizeof p, "/sys/block/%s/size", e->d_name);
        long long sectors = read_line(p, v, sizeof v) ? atoll(v) : 0;
        if (sectors <= 0)
            continue;                       /* a card reader without a card */
        snprintf(p, sizeof p, "/sys/block/%s/device/vendor", e->d_name);
        read_line(p, vendor, sizeof vendor);
        snprintf(p, sizeof p, "/sys/block/%s/device/%s", e->d_name, strncmp(e->d_name, "mmcblk", 6) ? "model" : "name");
        read_line(p, model, sizeof model);
        Stick *s = &out[n++];
        snprintf(s->dev, sizeof s->dev, "/dev/%s", e->d_name);
        s->size = sectors * 512;
        char sz[32];
        size_text(s->size, sz, sizeof sz);
        const char *what = *model ? model : !strncmp(e->d_name, "mmcblk", 6) ? _("SD card") : _("USB stick");
        snprintf(s->label, sizeof s->label, "%.60s%s%.120s, %s, %.60s", *vendor && strcmp(vendor, "ATA") ? vendor : "",
                 *vendor && strcmp(vendor, "ATA") ? " " : "", what, sz, s->dev);
    }
    if (d)
        closedir(d);
    return n;
}

static void refresh_sticks(void)
{
    Stick now[MAX_STICKS];
    int n = list_sticks(now), same = n == D.n;
    for (int i = 0; same && i < n; i++)
        same = !strcmp(now[i].dev, D.st[i].dev) && now[i].size == D.st[i].size;
    if (same)
        return;
    int pick = sx_dropdown_get(D.stick), keep = -1;
    for (int i = 0; pick >= 0 && pick < D.n && i < n; i++)
        if (!strcmp(now[i].dev, D.st[pick].dev))
            keep = i;
    memcpy(D.st, now, sizeof now);
    D.n = n;
    static const char *none[1];
    none[0] = _("No stick plugged in");
    for (int i = 0; i < n; i++)
        D.names[i] = D.st[i].label;
    sx_dropdown_set_items(D.stick, n ? D.names : none, n ? n : 1, n ? (keep >= 0 ? keep : 0) : 0);
    sx_widget_disable(D.stick, n == 0);
    sx_widget_disable(D.b_write, n == 0 || D.pid > 0);
}

static void poll_sticks(SxApp *a, void *data)  /* plugged in or pulled out: the list follows */
{
    (void) data;
    if (D.pid <= 0)
        refresh_sticks();
    sx_after(a, 1500, poll_sticks, NULL);
}

/* ---- writing ---- */
static void ended(void)
{
    if (D.out_fd >= 0) {
        sx_unwatch(D.a, D.out_fd);
        close(D.out_fd);
    }
    if (D.in_fd >= 0)
        close(D.in_fd);
    D.out_fd = D.in_fd = -1;
    int status = 0;
    if (D.pid > 0)
        waitpid(D.pid, &status, 0);
    D.pid = 0;
    if (!D.ended) {                         /* gone without a word: pkexec refused, or cancelled */
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        say(code == 126 || code == 127 ? _("Not written: no password.") : _("Stopped: the stick is half written."));
        D.bar->part = 0;
    }
    D.phase = 0;
    sx_widget_show(D.b_cancel, 0);
    sx_widget_disable(D.b_write, D.n == 0);
    sx_widget_disable(D.b_choose, 0);
    sx_widget_disable(D.stick, D.n == 0);
    sx_widget_redraw(&D.bar->base);
    sx_window_relayout(D.win);
}

static void one_line(const char *l)
{
    char t[600];
    if (!strncmp(l, "phase:", 6)) {
        D.phase = !strcmp(l + 6, "checking") ? 2 : 1;
        D.bar->part = 0;
        say(D.phase == 2 ? _("Checking…") : _("Writing…"));
    } else if (!strncmp(l, "t:", 2)) {
        D.total = atoll(l + 2);
    } else if (!strncmp(l, "p:", 2) && D.total > 0) {
        long long done = atoll(l + 2);
        D.bar->part = (double) done / (double) D.total;
        char a[32], b[32];
        size_text(done, a, sizeof a);
        size_text(D.total, b, sizeof b);
        snprintf(t, sizeof t, "%s %s / %s", D.phase == 2 ? _("Checking:") : _("Writing:"), a, b);
        sx_label_set(D.status, t);
    } else if (!strcmp(l, "done")) {
        D.ended = 1;
        D.bar->part = 1;
        say(_("Done: written and checked."));
    } else if (!strncmp(l, "error:", 6)) {
        D.ended = 1;
        snprintf(t, sizeof t, _("Not written: %s"), l + 6);
        say(t);
    }
    sx_widget_redraw(&D.bar->base);
}

static void from_helper(SxApp *a, void *data)
{
    (void) a, (void) data;
    ssize_t k = read(D.out_fd, D.buf + D.bn, sizeof D.buf - 1 - D.bn);
    if (k <= 0) {
        ended();
        return;
    }
    D.bn += (size_t) k;
    D.buf[D.bn] = 0;
    char *s = D.buf, *nl;
    while ((nl = strchr(s, '\n'))) {
        *nl = 0;
        one_line(s);
        s = nl + 1;
    }
    D.bn = strlen(s);
    memmove(D.buf, s, D.bn + 1);
    if (D.bn >= sizeof D.buf - 1)
        D.bn = 0;                           /* a line that long isn't ours */
}

static void start(const char *img, const char *dev)
{
    int out[2], in[2];
    if (pipe2(out, O_CLOEXEC) || pipe2(in, O_CLOEXEC)) {
        say(_("Couldn't start writing."));
        return;
    }
    int test = getenv("SLYNXDISK_TEST") != NULL;
    pid_t p = fork();
    if (p == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        char helper[] = LIBEXECDIR "/slynx-roothelper", w[] = "disk-write", pk[] = "pkexec";
        const char *self = getenv("SLYNXDISK_HELPER");     /* the build's, for trying it out */
        if (test) {
            char *argv[] = { (char *) (self ? self : helper), w, (char *) img, (char *) dev, NULL };
            execv(argv[0], argv);
        } else {
            char *argv[] = { pk, helper, w, (char *) img, (char *) dev, NULL };
            execvp("pkexec", argv);
        }
        _exit(127);
    }
    close(out[1]);
    close(in[0]);
    if (p < 0) {
        close(out[0]);
        close(in[1]);
        say(_("Couldn't start writing."));
        return;
    }
    D.pid = p, D.out_fd = out[0], D.in_fd = in[1], D.bn = 0, D.total = 0, D.ended = 0, D.phase = 0;
    D.bar->part = 0;
    sx_watch(D.a, D.out_fd, from_helper, NULL);
    sx_widget_show(D.b_cancel, 1);
    sx_widget_disable(D.b_write, 1);
    sx_widget_disable(D.b_choose, 1);
    sx_widget_disable(D.stick, 1);
    say(_("Password…"));
}

static char GO_IMG[PATH_MAX], GO_DEV[PATH_MAX];

static void write_answer(int button, const char *text, int ticked, void *data)
{
    (void) text, (void) ticked, (void) data;
    if (button == 1)
        start(GO_IMG, GO_DEV);
}

static void on_write(SxWidget *w, void *d)
{
    (void) w, (void) d;
    const char *img = sx_entry_get(D.img);
    int k = sx_dropdown_get(D.stick);
    struct stat st;
    if (!*img || stat(img, &st) != 0 || !S_ISREG(st.st_mode)) {
        say(_("Choose an image."));
        return;
    }
    if (k < 0 || k >= D.n)
        return;
    if (st.st_size > D.st[k].size) {
        char a[32], b[32], t[300];
        size_text(st.st_size, a, sizeof a);
        size_text(D.st[k].size, b, sizeof b);
        snprintf(t, sizeof t, _("Image %s, stick only %s."), a, b);
        say(t);
        return;
    }
    snprintf(GO_IMG, sizeof GO_IMG, "%s", img);
    snprintf(GO_DEV, sizeof GO_DEV, "%s", D.st[k].dev);
    const char *base = strrchr(img, '/');
    char q[1200];
    snprintf(q, sizeof q, _("Everything on %s will be erased.\nWrite “%s” onto it?"), D.st[k].label, base ? base + 1 : img);
    const char *b[] = { _("Cancel"), _("Erase and write") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(D.a, D.win, _("Write to USB stick"), q, b, 2, &o, write_answer, NULL);
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (D.in_fd >= 0 && write(D.in_fd, "c\n", 2) < 0)
        kill(D.pid, SIGTERM);
    say(_("Stopping…"));
}

static void chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    D.picking = 0;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (*p) {
        sx_entry_set(D.img, p);
        say("");
    }
}

static void on_choose(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (D.picking)
        return;
    const char *h = getenv("HOME");
    char start_at[PATH_MAX];
    snprintf(start_at, sizeof start_at, "%s/Downloads", h ? h : "/");
    struct stat st;
    if (stat(start_at, &st) != 0)
        snprintf(start_at, sizeof start_at, "%s", h ? h : "/");
    char *argv[] = { "millersx", "--choose", "file", start_at, NULL };
    if (sx_run_async(D.a, argv, NULL, NULL, SX_RUN_QUIET, chosen, NULL) >= 0)
        D.picking = 1;
}

/* ---- the window ---- */
static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), ch = sx_control_height(a), lw = 0, bw, bh, y = pad;
    SxWidget *labs[] = { D.lab_img, D.lab_stick };
    for (int i = 0; i < 2; i++) {
        sx_widget_size(labs[i], &bw, &bh);
        lw = bw > lw ? bw : lw;
    }
    int fx = pad + lw + pad, fw = w->w - fx - pad;
    sx_widget_size(D.lab_img, &bw, &bh);
    sx_widget_place(D.lab_img, pad, y + (ch - bh) / 2, bw, bh);
    sx_widget_size(D.b_choose, &bw, &bh);
    sx_widget_place(D.b_choose, w->w - pad - bw, y, bw, ch);
    sx_widget_place(D.img, fx, y, fw - bw - pad / 2, ch);
    y += ch + pad / 2;
    sx_widget_size(D.lab_stick, &bw, &bh);
    sx_widget_place(D.lab_stick, pad, y + (ch - bh) / 2, bw, bh);
    sx_widget_place(D.stick, fx, y, fw, ch);
    y += ch + pad;
    sx_widget_place(&D.bar->base, fx, y, fw, sx_px(a, 8));
    y += sx_px(a, 8) + pad / 2;
    int sh;
    sx_widget_size(D.status, &bw, &sh);
    sx_widget_place(D.status, fx, y, fw, sh);
    int by = w->h - pad - ch;
    sx_widget_size(D.b_write, &bw, &bh);
    sx_widget_place(D.b_write, w->w - pad - bw, by, bw, ch);
    int cx = w->w - pad - bw - pad / 2;
    sx_widget_size(D.b_cancel, &bw, &bh);
    sx_widget_place(D.b_cancel, cx - bw, by, bw, ch);
}

static void gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    if (D.pid > 0 && D.in_fd >= 0)          /* closed while writing: the helper stops (its stdin ends) */
        close(D.in_fd), D.in_fd = -1;
    D.a->quit = 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynxdisk [IMAGE]   an ISO or a .img onto a USB stick or an SD card\n");
        return 0;
    }
    D.a = sx_open();
    if (!D.a)
        return 1;
    D.win = sx_window_new(D.a, _("slynxdisk"), sx_px(D.a, 620), sx_px(D.a, 250), sx_px(D.a, 480), sx_px(D.a, 230), paint,
                          NULL, NULL);
    if (!D.win)
        return 1;
    sx_window_main(D.win);
    D.win->on_destroy = gone;
    D.lab_img = sx_label_new(D.win, _("Image"), SX_LABEL_NORMAL);
    const char *img = argc > 1 ? argv[1] : "";
    if (!strncmp(img, "file://", 7))
        img += 7;
    D.img = sx_entry_new(D.win, img, _("ISO or .img"));
    D.b_choose = sx_button_new(D.win, _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(D.b_choose, on_choose, NULL);
    D.lab_stick = sx_label_new(D.win, _("Stick"), SX_LABEL_NORMAL);
    D.stick = sx_dropdown_new(D.win, NULL, 0, 0);
    D.bar = calloc(1, sizeof *D.bar);
    D.bar->base.cls = &BAR;
    D.bar->base.visible = 1;
    sx_window_add(D.win, &D.bar->base);
    D.status = sx_label_new(D.win, "", SX_LABEL_DIM);
    D.b_write = sx_button_new(D.win, _("Write…"), SX_BUTTON_DANGER);
    sx_widget_on_change(D.b_write, on_write, NULL);
    D.b_cancel = sx_button_new(D.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(D.b_cancel, on_cancel, NULL);
    sx_widget_show(D.b_cancel, 0);
    D.n = -1;                               /* the first look fills the list */
    refresh_sticks();
    sx_after(D.a, 1500, poll_sticks, NULL);
    D.win->layout = layout;
    sx_window_relayout(D.win);
    sx_main(D.a);
    if (D.pid > 0) {                        /* waiting for it to stop: never a helper left writing alone */
        if (D.in_fd >= 0)
            close(D.in_fd);
        waitpid(D.pid, NULL, 0);
    }
    return 0;
}
