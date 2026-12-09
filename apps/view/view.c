/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxview: slynx's picture viewer (a double click on a picture opened Chromium).
 * Pictures only; read by libslynx (sx_pic_*: JPEG turned as its EXIF says, PNG, WebP, SVG, and
 * through ffmpeg AVIF, HEIC, TIFF, GIF's first frame …).
 *
 *   slynxview PICTURE | FOLDER     that picture (the folder: its first), the others of its folder
 *                                  one key away
 *   slynxview FILE.pdf             its pages as pictures (pdftoppm draws them in a process of its
 *                                  own: nothing in a PDF runs, a bad one takes only that down)
 *
 *   ← → (Backspace, Space, PgUp, PgDn)   the one before / after in its folder (a PDF: its pages
 *                     first, then on)   Home / End: first, last    ‹ › at the sides: the same
 *   the wheel, + -    bigger, smaller (round the mouse)    1  as big as it is (1:1)    0  fitted again
 *   drag              move it around when it's bigger than the window
 *   F (F11)           full screen, Esc out of it           R / L   turned right / left
 *   right click       Open with ▸, turn, full screen, Show in millerSX    Ctrl+W, Ctrl+Q  close
 *
 * Fitted, a picture is never made bigger than it is. A picture larger than 8192 pixels is read at
 * 8192 (1:1 means that then). */
#define _GNU_SOURCE
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_SIDE 8192

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *view;
    char dir[PATH_MAX];
    char **files;                   /* the pictures of its folder, in order */
    int n, cur;
    uint32_t *px;                   /* the picture as read (turned as asked) */
    int pw, ph;
    SxImage *img;
    double zoom;                    /* screen pixels per picture pixel */
    double ox, oy;                  /* where its top left is, in the view */
    int fit;                        /* fitted to the window (again when it changes size) */
    int full;                       /* full screen */
    int dragging, dx, dy;
    double dox, doy;
    char err[300];
    int pdf, page, pages, box;          /* a PDF shown: its page (from 1), how many, drawn this big */
    int sharpen;                        /* the timer that draws a zoomed page anew, sharper */
    int hot;                            /* the side button under the mouse: -1 ‹, 1 ›, 0 none */
} V;

/* ---- the folder ---- */
static int pic_name(const char *name)
{
    int k = sx_pic_kind(name);
    return k == SX_PIC_OWN || k == SX_PIC_FFPICTURE;
}

static int by_name(const void *a, const void *b)
{
    return strverscmp(*(char *const *) a, *(char *const *) b);
}

static void read_folder(const char *picked)
{
    for (int i = 0; i < V.n; i++)
        free(V.files[i]);
    free(V.files);
    V.files = NULL;
    V.n = 0;
    V.cur = 0;
    DIR *d = opendir(V.dir);
    struct dirent *e;
    int cap = 0;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || !pic_name(e->d_name))
            continue;
        if (V.n == cap)
            V.files = realloc(V.files, sizeof *V.files * (size_t) (cap = cap ? cap * 2 : 64));
        V.files[V.n++] = strdup(e->d_name);
    }
    if (d)
        closedir(d);
    if (V.n > 1)
        qsort(V.files, (size_t) V.n, sizeof *V.files, by_name);
    for (int i = 0; picked && i < V.n; i++)
        if (!strcmp(V.files[i], picked))
            V.cur = i;
}

static void path_of(int i, char *out, size_t n)
{
    if (!sx_fitsn(out, n, "%s/%s", strcmp(V.dir, "/") ? V.dir : "", V.files[i]))
        *out = 0;                       /* too long: no path, never a cut one (another picture) */
}

/* ---- the picture ---- */
static void make_image(void)
{
    if (V.img)
        sx_image_free(V.img);
    V.img = V.px ? sx_image_new(V.app, V.px, V.pw, V.ph) : NULL;
}

static void place_fit(void)
{
    SxWidget *w = V.view;
    if (!V.img || w->w <= 0 || w->h <= 0)
        return;
    double z = (double) w->w / V.pw < (double) w->h / V.ph ? (double) w->w / V.pw : (double) w->h / V.ph;
    V.zoom = z > 1 ? 1 : z;             /* fitted, never bigger than it is */
    V.ox = (w->w - V.pw * V.zoom) / 2;
    V.oy = (w->h - V.ph * V.zoom) / 2;
    V.fit = 1;
}

/* smaller than the window: in its middle; bigger: no empty edge where there's picture to show */
static void clamp(void)
{
    SxWidget *w = V.view;
    double iw = V.pw * V.zoom, ih = V.ph * V.zoom;
    if (iw <= w->w)
        V.ox = (w->w - iw) / 2;
    else
        V.ox = V.ox > 0 ? 0 : V.ox < w->w - iw ? w->w - iw : V.ox;
    if (ih <= w->h)
        V.oy = (w->h - ih) / 2;
    else
        V.oy = V.oy > 0 ? 0 : V.oy < w->h - ih ? w->h - ih : V.oy;
}

static void set_title(void)
{
    char t[PATH_MAX + 64];
    if (V.n && V.pdf)
        snprintf(t, sizeof t, _("%s · page %d of %d — slynxview"), V.files[V.cur], V.page, V.pages);
    else if (V.n)
        snprintf(t, sizeof t, _("%s (%d of %d) — slynxview"), V.files[V.cur], V.cur + 1, V.n);
    else
        snprintf(t, sizeof t, "slynxview");
    sx_set_title(V.app, V.win->win, t);
}

/* a PDF's page, box pixels on its longer side */
static void render_page(int box)
{
    char p[PATH_MAX];
    path_of(V.cur, p, sizeof p);
    free(V.px);
    V.px = sx_pdf_page(p, V.page, box, 20000, &V.pw, &V.ph);
    V.box = box;
    snprintf(V.err, sizeof V.err, "%s", V.px ? "" : _("This page can't be drawn (pdftoppm, from poppler, draws PDFs)."));
    make_image();
}

static int page_box(void)                   /* a page drawn twice the window's height: sharp when fitted */
{
    int b = V.view && V.view->h > 0 ? 2 * V.view->h : 2000;
    return b > MAX_SIDE ? MAX_SIDE : b < 600 ? 600 : b;
}

static void show_at(int i, int last_page)
{
    if (!V.n)
        return;
    V.cur = (i % V.n + V.n) % V.n;
    free(V.px);
    V.px = NULL;
    char p[PATH_MAX];
    path_of(V.cur, p, sizeof p);
    int kind = sx_pic_kind(p);
    V.pdf = kind == SX_PIC_PDF;
    if (V.pdf) {
        V.pages = sx_pdf_pages(p);
        if (V.pages < 1)
            V.pages = 1;
        V.page = last_page ? V.pages : 1;
        render_page(page_box());
    } else {
        if (kind == SX_PIC_OWN)
            V.px = sx_pic_pixels(p, MAX_SIDE, &V.pw, &V.ph);
        else
            V.px = sx_pic_media(p, kind, MAX_SIDE, 8000, &V.pw, &V.ph);
        snprintf(V.err, sizeof V.err, "%s", V.px ? "" : _("This picture can't be read."));
        make_image();
    }
    place_fit();
    set_title();
    sx_widget_redraw(V.view);
}

static void show(int i)
{
    show_at(i, 0);
}

/* one on (d = 1) or back (-1): a PDF's pages first, then the folder's next one */
static void step(int d)
{
    if (V.pdf && V.page + d >= 1 && V.page + d <= V.pages) {
        V.page += d;
        render_page(page_box());
        place_fit();
        set_title();
        sx_widget_redraw(V.view);
        return;
    }
    if (V.n > 1)
        show_at(V.cur + d, d < 0);
}

/* turned a quarter: right (clockwise) or left */
static void turn(int right)
{
    if (!V.px)
        return;
    uint32_t *n = malloc((size_t) V.pw * (size_t) V.ph * 4);
    if (!n)
        return;
    for (int y = 0; y < V.ph; y++)
        for (int x = 0; x < V.pw; x++) {
            int nx = right ? V.ph - 1 - y : y, ny = right ? x : V.pw - 1 - x;
            n[(size_t) ny * (size_t) V.ph + (size_t) nx] = V.px[(size_t) y * (size_t) V.pw + (size_t) x];
        }
    free(V.px);
    V.px = n;
    int t = V.pw;
    V.pw = V.ph;
    V.ph = t;
    make_image();
    place_fit();
    sx_widget_redraw(V.view);
}

/* the page as many pixels as it's shown with (at most MAX_SIDE): the view stays where it was */
static void sharpen_page(SxApp *a, void *d)
{
    (void) a, (void) d;
    V.sharpen = 0;
    if (!V.pdf || !V.px)
        return;
    int longer = V.pw > V.ph ? V.pw : V.ph, want = (int) (longer * V.zoom);
    if (want > MAX_SIDE)
        want = MAX_SIDE;
    if (want <= V.box * 21 / 20)        /* sharp enough already */
        return;
    int ow = V.pw;
    render_page(want);
    if (!V.px || !ow)
        return;
    V.zoom *= (double) ow / V.pw;       /* more pixels, the same size on the screen */
    clamp();
    sx_widget_redraw(V.view);
}

/* bigger or smaller by f, the point at (mx, my) staying where it is */
static void zoom_at(double f, double mx, double my)
{
    double z = V.zoom * f;
    if (z < 0.02)
        z = 0.02;
    if (z > 32)
        z = 32;
    V.ox = mx - (mx - V.ox) * z / V.zoom;
    V.oy = my - (my - V.oy) * z / V.zoom;
    V.zoom = z;
    V.fit = 0;
    clamp();
    sx_widget_redraw(V.view);
    if (V.pdf) {                        /* a page zoomed in: drawn anew, sharper, once the wheel rests */
        if (V.sharpen)
            sx_after_cancel(V.app, V.sharpen);
        V.sharpen = sx_after(V.app, 300, sharpen_page, NULL);
    }
}

static void set_full(int on)
{
    SxApp *a = V.app;
    V.full = on;
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = V.win->win;
    e.xclient.message_type = XInternAtom(a->dpy, "_NET_WM_STATE", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = on ? 1 : 0;   /* add / remove */
    e.xclient.data.l[1] = (long) XInternAtom(a->dpy, "_NET_WM_STATE_FULLSCREEN", False);
    e.xclient.data.l[3] = 1;
    XSendEvent(a->dpy, a->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    XFlush(a->dpy);
}

/* ---- ‹ › at the sides, in the middle: for those who don't think of the arrow keys ---- */
static int can_step(void)
{
    return V.n > 1 || (V.pdf && V.pages > 1);
}

static void button_at(SxWidget *w, int side, double *cx, double *cy, double *r)
{
    SxApp *a = w->win->app;
    *r = sx_px(a, 18);
    *cx = side < 0 ? w->x + sx_px(a, 12) + *r : w->x + w->w - sx_px(a, 12) - *r;
    *cy = w->y + w->h / 2.0;
}

static int button_hit(SxWidget *w, int x, int y)        /* x, y in the widget: -1 ‹, 1 ›, 0 none */
{
    if (!can_step())
        return 0;
    for (int side = -1; side <= 1; side += 2) {
        double cx, cy, r;
        button_at(w, side, &cx, &cy, &r);
        double dx = w->x + x - cx, dy = w->y + y - cy;
        if (dx * dx + dy * dy <= (r + 4) * (r + 4))
            return side;
    }
    return 0;
}

static void side_buttons(SxWidget *w, SxCanvas *c)
{
    if (!can_step())
        return;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    for (int side = -1; side <= 1; side += 2) {
        double cx, cy, r;
        button_at(w, side, &cx, &cy, &r);
        XftColor round, ink;
        sx_color_mix(a, &t->sidebar, &t->fg, V.hot == side ? 22 : 10, &round);
        sx_circle(c, &round, cx, cy, r);
        ink = V.hot == side ? t->fg : t->dim;
        double s = r * 0.32, lw = sx_px(a, 2) > 1 ? sx_px(a, 2) : 2;
        sx_line(c, &ink, cx + side * -s * 0.5, cy - s, cx + side * s * 0.5, cy, lw);
        sx_line(c, &ink, cx + side * s * 0.5, cy, cx + side * -s * 0.5, cy + s, lw);
    }
}

/* ---- the view: the picture, and a quiet line about it ---- */
static void view_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->sidebar, w->x, w->y, w->w, w->h);
    if (!V.img) {
        const char *m = *V.err ? V.err : V.n ? "" : _("No pictures here.");
        sx_text(c, a->font, &t->dim, w->x + (w->w - sx_text_width(a, a->font, m)) / 2, w->y + w->h / 2, m);
        return;
    }
    double s = V.zoom;
    int x = w->x + (int) lround(V.ox), y = w->y + (int) lround(V.oy);
    int dw = (int) lround(V.pw * s), dh = (int) lround(V.ph * s);
    XTransform tr = { { { XDoubleToFixed(1 / s), 0, 0 }, { 0, XDoubleToFixed(1 / s), 0 }, { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(a->dpy, V.img->pic, &tr);
    XRenderSetPictureFilter(a->dpy, V.img->pic, s >= 2 ? FilterNearest : FilterBilinear, NULL, 0);
    /* only the part in the window */
    int cx = x < w->x ? w->x : x, cy = y < w->y ? w->y : y;
    int cw = (x + dw < w->x + w->w ? x + dw : w->x + w->w) - cx, chh = (y + dh < w->y + w->h ? y + dh : w->y + w->h) - cy;
    if (cw > 0 && chh > 0)
        XRenderComposite(a->dpy, PictOpOver, V.img->pic, None, c->pic, cx - x, cy - y, 0, 0, cx, cy, (unsigned) cw,
                         (unsigned) chh);
    side_buttons(w, c);
    if (!V.full) {                      /* which one, how big, how far zoomed: quietly, bottom left */
        char info[200];
        if (V.pdf)
            snprintf(info, sizeof info, _("page %d / %d"), V.page, V.pages);
        else
            snprintf(info, sizeof info, "%d / %d   ·   %d × %d   ·   %d %%", V.cur + 1, V.n, V.pw, V.ph,
                     (int) lround(V.zoom * 100));
        XftFont *f = a->font_small ? a->font_small : a->font;
        int pad = sx_px(a, 8), th = sx_font_height(f);
        XftColor band;
        sx_color_mix(a, &t->sidebar, &t->bg, 50, &band);
        int tw = sx_text_width(a, f, info);
        sx_rrect(c, &band, w->x + pad, w->y + w->h - pad - th - pad, tw + 2 * pad, th + pad, sx_px(a, 4));
        sx_text(c, f, &t->dim, w->x + 2 * pad, w->y + w->h - pad - th - pad / 2, info);
    }
}

/* ---- the right click ---- */
static SxProgram **ALL, **FOR;
static int NALL, NFOR;

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void open_with(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char p[PATH_MAX];
    path_of(V.cur, p, sizeof p);
    sx_program_run(d, p);
}

enum { M_RIGHT, M_LEFT, M_FULL, M_MILLER };

static void menu_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char p[PATH_MAX];
    switch ((int) (intptr_t) d) {
    case M_RIGHT: turn(1); break;
    case M_LEFT: turn(0); break;
    case M_FULL: set_full(!V.full); break;
    case M_MILLER: {
        path_of(V.cur, p, sizeof p);
        char *argv[] = { "millersx", p, NULL };
        sx_spawn(argv, NULL);
        break;
    }
    }
}

static void context_menu(void)
{
    if (!V.n)
        return;
    SxMenu *m = sx_menu_new(V.app);
    char p[PATH_MAX], mime[128];
    path_of(V.cur, p, sizeof p);
    sx_mime_type(p, mime, sizeof mime);
    if (!ALL)
        ALL = sx_programs_load(&NALL);
    free(FOR);
    NFOR = sx_programs_for(ALL, NALL, mime, &FOR);
    SxMenu *sub = sx_menu_new(V.app);
    int any = 0;
    for (int i = 0; i < NFOR; i++)
        if (strcmp(FOR[i]->id, "slynxview.desktop")) {
            sx_menu_add(sub, FOR[i]->name, open_with, FOR[i]);
            any = 1;
        }
    if (!any)
        sx_menu_add(sub, _("No other program says it opens these"), NULL, NULL);
    sx_menu_add_sub(m, _("Open with"), sub);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Turn right\tR"), menu_do, (void *) (intptr_t) M_RIGHT);
    sx_menu_add(m, _("Turn left\tL"), menu_do, (void *) (intptr_t) M_LEFT);
    sx_menu_add(m, V.full ? _("Leave full screen\tEsc") : _("Full screen\tF"), menu_do, (void *) (intptr_t) M_FULL);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Show in millerSX"), menu_do, (void *) (intptr_t) M_MILLER);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- mouse and keys ---- */
static void view_motion(SxWidget *w, int x, int y)
{
    int hot = button_hit(w, x, y);
    if (hot != V.hot) {
        V.hot = hot;
        sx_widget_redraw(w);
    }
}

static void view_press(SxWidget *w, int x, int y, int button)
{
    if (button == 3) {
        context_menu();
        return;
    }
    int side = button == 1 ? button_hit(w, x, y) : 0;
    if (side) {
        step(side);
        return;
    }
    if (button == 1) {
        V.dragging = 1;
        V.dx = x, V.dy = y;
        V.dox = V.ox, V.doy = V.oy;
    }
}

static void view_drag(SxWidget *w, int x, int y)
{
    if (!V.dragging)
        return;
    V.ox = V.dox + (x - V.dx);
    V.oy = V.doy + (y - V.dy);
    V.fit = 0;
    clamp();
    sx_widget_redraw(w);
}

static void view_release(SxWidget *w, int x, int y, int inside)
{
    (void) w; (void) x; (void) y; (void) inside;
    V.dragging = 0;
}

static int view_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) w;
    zoom_at(dir < 0 ? 1.25 : 1 / 1.25, x, y);
    return 1;
}

static int view_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    if (state & ControlMask) {
        if (ks == XK_w || ks == XK_W || ks == XK_q || ks == XK_Q) {
            sx_window_close(w->win);
            return 1;
        }
        return 0;
    }
    switch (ks) {
    case XK_Right: case XK_space: case XK_Page_Down: case XK_KP_Page_Down:
        step(1);
        return 1;
    case XK_Left: case XK_BackSpace: case XK_Page_Up: case XK_KP_Page_Up:
        step(-1);
        return 1;
    case XK_Home:                       /* a PDF: its first page; else the folder's first */
        if (V.pdf && V.page > 1) {
            V.page = 2;
            step(-1);
        } else {
            show(0);
        }
        return 1;
    case XK_End:
        if (V.pdf && V.page < V.pages) {
            V.page = V.pages - 1;
            step(1);
        } else {
            show_at(V.n - 1, 1);
        }
        return 1;
    case XK_plus: case XK_equal: case XK_KP_Add:
        zoom_at(1.25, w->w / 2.0, w->h / 2.0);
        return 1;
    case XK_minus: case XK_KP_Subtract:
        zoom_at(1 / 1.25, w->w / 2.0, w->h / 2.0);
        return 1;
    case XK_1: case XK_KP_1:            /* as big as it is, round the middle */
        zoom_at(1 / V.zoom, w->w / 2.0, w->h / 2.0);
        return 1;
    case XK_0: case XK_KP_0:
        place_fit();
        sx_widget_redraw(w);
        return 1;
    case XK_f: case XK_F: case XK_F11:
        set_full(!V.full);
        return 1;
    case XK_Escape:
        if (V.full)
            set_full(0);
        return 1;
    case XK_r: case XK_R:
        turn(1);
        return 1;
    case XK_l: case XK_L:
        turn(0);
        return 1;
    case XK_Menu:
        context_menu();
        return 1;
    }
    return 0;
}

static const SxClass VIEW = { .name = "picture", .paint = view_paint, .press = view_press, .drag = view_drag,
                              .release = view_release, .scroll = view_scroll, .key = view_key,
                              .motion = view_motion };

static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!V.view)
        return;
    sx_widget_place(V.view, 0, 0, w->w, w->h);
    if (V.fit)
        place_fit();
    else
        clamp();
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynxview PICTURE | FOLDER | FILE.pdf\n  a picture, and the others of its folder one key away; a PDF's pages\n");
        return 0;
    }
    char real[PATH_MAX];
    const char *start = argc > 1 ? argv[1] : ".", *picked = NULL;
    if (!realpath(start, real)) {
        fprintf(stderr, "slynxview: %s: there's no such file\n", start);
        return 1;
    }
    struct stat st;
    if (stat(real, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(V.dir, sizeof V.dir, "%s", real);
    } else {
        char *sl = strrchr(real, '/');
        picked = sl + 1;
        snprintf(V.dir, sizeof V.dir, "%.*s", sl == real ? 1 : (int) (sl - real), real);
    }
    V.app = sx_open();
    if (!V.app)
        return 1;
    sx_pic_tmp_init();                  /* ffmpeg writes what it reads for us here */
    read_folder(picked);
    if (picked && V.n && strcmp(V.files[V.cur], picked)) {     /* not a picture we know: shown anyway */
        V.files = realloc(V.files, sizeof *V.files * (size_t) (V.n + 1));
        V.files[V.n] = strdup(picked);
        V.cur = V.n++;
    } else if (picked && !V.n) {
        V.files = malloc(sizeof *V.files);
        V.files[0] = strdup(picked);
        V.n = 1;
    }
    /* about two thirds of the screen, as slynxsys opens */
    int sw = DisplayWidth(V.app->dpy, V.app->screen), sh = DisplayHeight(V.app->dpy, V.app->screen);
    double sc = V.app->scale > 0 ? V.app->scale : 1;
    V.win = sx_window_new(V.app, _("slynxview"), (int) (sw * 0.66 / sc), (int) (sh * 0.7 / sc), 320, 240, NULL, layout,
                          NULL);
    sx_window_main(V.win);
    SxWidget *v = calloc(1, sizeof *v);
    v->cls = &VIEW;
    v->visible = v->focusable = 1;
    sx_window_add(V.win, v);
    V.view = v;
    sx_window_relayout(V.win);
    sx_window_focus(V.win, v);
    V.fit = 1;
    show(V.cur);
    sx_main(V.app);
    sx_pic_tmp_done();
    sx_close(V.app);
    return 0;
}
