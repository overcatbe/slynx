/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's search (Ctrl+F), millerX's way: names containing the typed text, in the folder the
 * keyboard is in and all folders below it, case alike. A child process walks the folders (shallow
 * ones first) and sends what it finds down a pipe; the results show up in a list where the columns
 * were. The preview shows the one picked, Enter or a double click opens it in the columns, Escape
 * goes back. Hidden files are searched when they are shown. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <X11/keysym.h>

#define FOUND_MAX 5000          /* a search that finds more stops there */
#define DELAY 300               /* ms after the last key before a search starts */

typedef struct {
    SxWidget base;
    char **path;                /* what was found */
    int n, cap, sel, top;
    struct timeval last_click;
    int last_row;
} Res;

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *entry, *info, *stop, *close;
    Res *res;
    int open;
    char root[PATH_MAX];
    pid_t pid;
    int fd;                     /* the walker's pipe, -1 none */
    char buf[PATH_MAX * 2];
    size_t got;
    int timer, folders, full;
} S = { .fd = -1 };

/* ---- the walker (the child) ---- */
static int contains(const char *hay, const char *needle)
{
    return sx_fold_contains(hay, needle);     /* ä, Σ … too, not only A to Z */
}

static int skip_dir(const char *path)
{
    static const char *const SKIP[] = { "/proc", "/sys", "/dev", "/run" };
    for (size_t i = 0; i < sizeof SKIP / sizeof SKIP[0]; i++)
        if (!strcmp(path, SKIP[i]))
            return 1;
    return 0;
}

/* breadth first: a queue of folders still to read */
static void walk(int out, const char *root, const char *needle, int hidden)
{
    size_t cap = 1024, head = 0, tail = 0;
    char **q = malloc(cap * sizeof *q);
    q[tail++] = strdup(root);
    int found = 0, folders = 0;
    FILE *f = fdopen(out, "w");
    while (head < tail) {
        char *dir = q[head++];
        DIR *d = opendir(dir);
        folders++;
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                const char *n = e->d_name;
                if (!strcmp(n, ".") || !strcmp(n, "..") || (n[0] == '.' && !hidden))
                    continue;
                char p[PATH_MAX];
                snprintf(p, sizeof p, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", n);
                /* one line per result: a name (or a folder above it) with a line break in it would
                 * make up results of its own ("x\nF/home/…": a file never found), so it isn't sent */
                if (contains(n, needle) && !strpbrk(p, "\n\r")) {
                    fprintf(f, "F%s\n", p);
                    if (++found >= FOUND_MAX) {
                        fprintf(f, "E%d full\n", folders);
                        fclose(f);
                        _exit(0);
                    }
                }
                int isdir = e->d_type == DT_DIR;
                if (e->d_type == DT_UNKNOWN) {
                    struct stat st;
                    isdir = lstat(p, &st) == 0 && S_ISDIR(st.st_mode);   /* links aren't followed */
                }
                if (isdir && !skip_dir(p)) {
                    if (tail == cap)
                        q = realloc(q, (cap *= 2) * sizeof *q);
                    q[tail++] = strdup(p);
                }
            }
            closedir(d);
        }
        free(dir);
        if (folders % 200 == 0) {
            fprintf(f, "D%d\n", folders);
            fflush(f);
        }
    }
    fprintf(f, "E%d\n", folders);
    fclose(f);
    _exit(0);
}

/* ---- the results list ---- */
static int row_h(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_px(a, a->theme.spacing);
}

static int rows_fit(Res *r)
{
    int rh = row_h(r->base.win->app);
    return rh ? r->base.h / rh : 1;
}

static void res_clear(Res *r)
{
    for (int i = 0; i < r->n; i++)
        free(r->path[i]);
    r->n = 0;
    r->sel = -1;
    r->top = 0;
    sx_widget_redraw(&r->base);
}

static void res_paint(SxWidget *w, SxCanvas *cv)
{
    Res *r = (Res *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_fill(cv, &t->sidebar, w->x, w->y, w->w, w->h);
    sx_fill(cv, &t->border, w->x + w->w - 1, w->y, 1, w->h);
    int rh = row_h(a), pad = sx_px(a, 10), focus = w->focus;
    XftColor quiet;
    sx_color_mix(a, &t->sidebar, &t->accent, 22, &quiet);
    sx_canvas_clip(cv, w->x, w->y, w->w - 1, w->h);
    /* the name, then where it is (dim, from the searched folder on) */
    size_t rl = strlen(S.root);
    for (int i = r->top; i < r->n && (i - r->top) * rh < w->h; i++) {
        int y = w->y + (i - r->top) * rh, ty = y + (rh - sx_font_height(a->font)) / 2;
        const XftColor *fg = &t->fg, *dim = &t->dim;
        if (i == r->sel) {
            sx_fill(cv, focus ? &t->accent : &quiet, w->x, y, w->w - 1, rh);
            if (focus)
                fg = dim = &t->accent_text;
        }
        const char *p = r->path[i], *slash = strrchr(p, '/');
        const char *name = slash ? slash + 1 : p;
        char fit[PATH_MAX + 8], where[PATH_MAX];
        int room = w->w - 2 * pad;
        sx_text_fit(a, a->font, name, room * 6 / 10, fit, sizeof fit);
        sx_text(cv, a->font, fg, w->x + pad, ty, fit);
        int nw = sx_text_width(a, a->font, fit) + pad * 2;
        /* the folder it's in, from the searched one on ("here", "sub/dir") */
        int dl = slash ? (int) (slash - p) : 0;
        if (dl == (int) rl || (dl == 0 && !strcmp(S.root, "/")))
            /* TRANSLATORS: in search results, where a find is: in the searched folder itself */
            snprintf(where, sizeof where, "%s", _("here"));
        else if (!strncmp(p, S.root, rl) && dl > (int) rl)
            snprintf(where, sizeof where, "%.*s", dl - (int) rl - (strcmp(S.root, "/") ? 1 : 0),
                     p + rl + (strcmp(S.root, "/") ? 1 : 0));
        else
            snprintf(where, sizeof where, "%.*s", dl, p);
        if (room - nw > pad * 3) {
            sx_text_fit(a, a->font, where, room - nw, fit, sizeof fit);
            sx_text(cv, a->font, dim, w->x + pad + nw, ty, fit);
        }
    }
    sx_canvas_unclip(cv);
}

static void keep_in_view(Res *r)
{
    int k = rows_fit(r);
    if (r->sel < 0)
        return;
    if (r->sel < r->top)
        r->top = r->sel;
    if (r->sel >= r->top + k)
        r->top = r->sel - k + 1;
    if (r->top < 0)
        r->top = 0;
}

static void res_pick(Res *r, int i)
{
    if (i < 0 || i >= r->n)
        return;
    r->sel = i;
    keep_in_view(r);
    files_preview(r->path[i]);
    sx_widget_redraw(&r->base);
}

/* the found one, opened in the columns; the search goes */
static void res_open(Res *r)
{
    if (r->sel < 0 || r->sel >= r->n)
        return;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", r->path[r->sel]);
    search_close();
    files_go(p);
}

static void res_press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    Res *r = (Res *) w;
    int row = r->top + y / row_h(w->win->app);
    if (row >= r->n || (button != 1 && button != 3))
        return;
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - r->last_click.tv_sec) * 1000 + (now.tv_usec - r->last_click.tv_usec) / 1000;
    int twice = button == 1 && ms < 400 && row == r->last_row;
    r->last_click = now;
    r->last_row = twice ? -1 : row;
    res_pick(r, row);
    if (twice)
        res_open(r);
}

static int res_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Res *r = (Res *) w;
    int was = r->top, max = r->n - rows_fit(r);
    r->top += dir * 3;
    if (r->top > max)
        r->top = max;
    if (r->top < 0)
        r->top = 0;
    sx_widget_redraw(w);
    return r->top != was;
}

static int res_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    Res *r = (Res *) w;
    if (state & (ControlMask | Mod1Mask))
        return 0;
    int k = rows_fit(r);
    switch (ks) {
    case XK_Up:
        if (r->sel <= 0)
            sx_window_focus(S.win, S.entry);     /* above the first: back to typing */
        else
            res_pick(r, r->sel - 1);
        return 1;
    case XK_Down:
        res_pick(r, r->sel < r->n - 1 ? r->sel + 1 : r->n - 1);
        return 1;
    case XK_Page_Up:
        res_pick(r, r->sel - k > 0 ? r->sel - k : 0);
        return 1;
    case XK_Page_Down:
        res_pick(r, r->sel + k < r->n ? r->sel + k : r->n - 1);
        return 1;
    case XK_Home:
        res_pick(r, 0);
        return 1;
    case XK_End:
        res_pick(r, r->n - 1);
        return 1;
    case XK_Return:
    case XK_KP_Enter:
        res_open(r);
        return 1;
    }
    return 0;
}

static void res_destroy(SxWidget *w)
{
    Res *r = (Res *) w;
    res_clear(r);
    free(r->path);
}

static const SxClass RESULTS = { .name = "results", .paint = res_paint, .press = res_press, .key = res_key,
                                 .scroll = res_scroll, .destroy = res_destroy, .swipe = 1 };

static void res_add(Res *r, const char *p)
{
    if (r->n == r->cap) {
        r->cap = r->cap ? r->cap * 2 : 256;
        r->path = realloc(r->path, sizeof *r->path * (size_t) r->cap);
    }
    r->path[r->n++] = strdup(p);
}

/* ---- running one ---- */
static void set_info(void)
{
    char s[200];
    if (S.fd >= 0)
        snprintf(s, sizeof s, _("%d found, %d folders looked into…"), S.res->n, S.folders);
    else if (S.full)
        snprintf(s, sizeof s, _("%d found: stopped there, type more to narrow it"), S.res->n);
    else if (*sx_entry_get(S.entry))
        snprintf(s, sizeof s, _("%d found in %d folders"), S.res->n, S.folders);
    else
        snprintf(s, sizeof s, "%s", _("Type a part of the name"));
    sx_label_set(S.info, s);
    sx_widget_show(S.stop, S.fd >= 0);
    sx_window_relayout(S.win);
}

static void stop_walk(void)
{
    if (S.fd >= 0) {
        sx_unwatch(S.app, S.fd);
        close(S.fd);
        S.fd = -1;
    }
    if (S.pid > 0) {
        kill(S.pid, SIGKILL);
        S.pid = 0;              /* SIGCHLD is ignored: it's reaped by itself */
    }
}

static void on_pipe(SxApp *a, void *d)
{
    (void) a; (void) d;
    ssize_t k = read(S.fd, S.buf + S.got, sizeof S.buf - S.got - 1);
    if (k <= 0) {
        stop_walk();
        set_info();
        return;
    }
    S.got += (size_t) k;
    char *s = S.buf, *nl;
    while ((nl = memchr(s, '\n', S.got - (size_t) (s - S.buf)))) {
        *nl = 0;
        if (*s == 'F')
            res_add(S.res, s + 1);
        else if (*s == 'D' || *s == 'E') {
            S.folders = atoi(s + 1);
            if (*s == 'E')
                S.full = strstr(s, "full") != NULL;
        }
        s = nl + 1;
    }
    S.got -= (size_t) (s - S.buf);
    memmove(S.buf, s, S.got);
    if (S.got >= sizeof S.buf - 1)      /* a line longer than any path: drop it */
        S.got = 0;
    sx_widget_redraw(&S.res->base);
    set_info();
}

static void start(SxApp *a, void *d)
{
    (void) d;
    S.timer = 0;
    stop_walk();
    res_clear(S.res);
    files_preview(NULL);
    S.folders = 0;
    S.full = 0;
    S.got = 0;
    const char *needle = sx_entry_get(S.entry);
    if (!*needle) {
        set_info();
        return;
    }
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        close(fds[0]);
        signal(SIGPIPE, SIG_DFL);
        walk(fds[1], S.root, needle, files_hidden_shown());
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return;
    }
    S.pid = pid;
    S.fd = fds[0];
    sx_watch(a, S.fd, on_pipe, NULL);
    set_info();
}

static void on_typed(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (S.timer)
        sx_after_cancel(S.app, S.timer);
    S.timer = sx_after(S.app, DELAY, start, NULL);
}

static void on_stop(SxWidget *w, void *d)
{
    (void) w; (void) d;
    stop_walk();
    set_info();
}

static void on_close(SxWidget *w, void *d)
{
    (void) w; (void) d;
    search_close();
}

/* ---- what main.c asks ---- */
void search_init(SxWindow *win)
{
    S.app = win->app;
    S.win = win;
    S.entry = sx_entry_new(win, "", _("A part of the name"));
    sx_entry_search(S.entry, 1);
    sx_entry_live(S.entry, 1);
    sx_widget_on_change(S.entry, on_typed, NULL);
    S.info = sx_label_new(win, "", SX_LABEL_DIM);
    S.stop = sx_button_new(win, _("Stop"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.stop, on_stop, NULL);
    S.close = sx_button_new(win, _("Back"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.close, on_close, NULL);
    S.res = calloc(1, sizeof *S.res);
    S.res->base.cls = &RESULTS;
    S.res->base.focusable = 1;
    S.res->sel = -1;
    S.res->last_row = -1;
    sx_window_add(win, &S.res->base);
    search_close();
}

int search_is_open(void)
{
    return S.open;
}

void search_open(const char *root)
{
    snprintf(S.root, sizeof S.root, "%s", root);
    S.open = 1;
    SxWidget *all[] = { S.entry, S.info, S.close, &S.res->base };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        sx_widget_show(all[i], 1);
    sx_entry_select(S.entry, 0, -1);
    sx_window_focus(S.win, S.entry);
    if (*sx_entry_get(S.entry))
        start(S.app, NULL);         /* the last search, in this folder now */
    else
        set_info();
    sx_window_relayout(S.win);
}

void search_close(void)
{
    if (S.timer)
        sx_after_cancel(S.app, S.timer);
    S.timer = 0;
    stop_walk();
    int was = S.open;
    S.open = 0;
    SxWidget *all[] = { S.entry, S.info, S.stop, S.close, &S.res->base };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        sx_widget_show(all[i], 0);
    res_clear(S.res);
    if (was)
        files_search_closed();
}

/* the search line (x, y, w: its height is returned) and the results (where the columns are) */
int search_place_bar(int x, int y, int w)
{
    SxApp *a = S.app;
    int gap = sx_px(a, 8), ew, eh, bw, bh, sw, sh, iw, ih;
    sx_widget_size(S.entry, &ew, &eh);
    sx_widget_size(S.close, &bw, &bh);
    sx_widget_size(S.stop, &sw, &sh);
    sx_widget_size(S.info, &iw, &ih);
    int h = eh > bh ? eh : bh;
    int right = x + w;
    sx_widget_place(S.close, right - bw, y + (h - bh) / 2, bw, bh);
    right -= bw + gap;
    if (S.fd >= 0) {
        sx_widget_place(S.stop, right - sw, y + (h - sh) / 2, sw, sh);
        right -= sw + gap;
    }
    int entry_w = w / 2 > sx_px(a, 280) ? w / 2 : sx_px(a, 280);
    if (entry_w > right - x - gap)
        entry_w = right - x - gap;
    sx_widget_place(S.entry, x, y, entry_w, h);
    sx_widget_place(S.info, x + entry_w + gap, y + (h - ih) / 2, right - x - entry_w - gap, ih);
    return h;
}

void search_place_list(int x, int y, int w, int h)
{
    sx_widget_place(&S.res->base, x, y, w, h);
    keep_in_view(S.res);
}

/* keys while it's open: 1 = ours */
int search_key(KeySym ks, unsigned state)
{
    (void) state;
    if (!S.open)
        return 0;
    if (ks == XK_Escape) {
        search_close();
        return 1;
    }
    if (S.win->focus == S.entry && (ks == XK_Down || ks == XK_Return || ks == XK_KP_Enter)) {
        if (S.timer) {              /* Enter before the pause: search now */
            sx_after_cancel(S.app, S.timer);
            start(S.app, NULL);
        }
        if (S.res->n) {
            sx_window_focus(S.win, &S.res->base);
            res_pick(S.res, S.res->sel >= 0 ? S.res->sel : 0);
        }
        return 1;
    }
    return 0;
}
