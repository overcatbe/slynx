/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The window: the categories, a search field, the news as cards of one size. A card without a picture has a gradient in
 * its medium's colour. ▲▼ votes for the medium in the category shown (under All: in all of the entry's); the order
 * follows with the next fetch or tab, no card jumps away under the mouse. */
#define _GNU_SOURCE
#include "news.h"
#include "../../lib/slynx.h"
#include <X11/keysym.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE 60                         /* cards at first, and so many more at the end */
#define CATS 60

typedef struct {
    SxImage *im;
    int state;                          /* 0 not looked for yet, 1 there, -1 none */
    int vote;
    XftColor colour;                    /* its medium's */
} Card;

typedef struct {
    SxWidget base;
    int hot, part;                      /* the card under the mouse; PART_* */
} Grid;

enum { PART_CARD, PART_UP, PART_DOWN };

static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *tabs, *drop, *search, *say, *fetch;
    Grid *grid;
    SxScroll *scroll;
    SxJson *list, *found;               /* all of it; what's shown */
    Card *card;
    int n, most, partly;
    NewsFeed *feed;
    int n_feeds;
    char *cat[CATS];                    /* [0] "": all */
    int n_cats, at;
    int fetching, loader, typed;
    struct timespec stamp;
    int menu_card;
    int cols, cw, ch, ih, gap, edge;    /* the cards: columns, size, the picture's height */
} N;

static const char *str(const SxJson *o, const char *key)
{
    return sx_json_str_or(sx_json_get(o, key), "");
}

/* ---- the colours ---- */
static void colour_of(const char *source, char out[8])
{
    const char *colour = "0";
    for (int i = 0; i < N.n_feeds; i++)
        if (!strcmp(N.feed[i].name, source)) {
            colour = N.feed[i].colour;
            break;
        }
    news_colour(N.a, colour, out);
}

/* ---- the list ---- */
static void cards_free(void)
{
    for (int i = 0; i < N.n; i++)
        if (N.card[i].im)
            sx_image_free(N.card[i].im);
    free(N.card);
    N.card = NULL;
    N.n = 0;
    sx_json_free(N.found);
    N.found = NULL;
}

static void colours(void)
{
    for (int i = 0; i < N.n; i++) {
        char hex[8];
        colour_of(str(sx_json_at(N.found, (size_t) i), "source"), hex);
        N.card[i].colour = sx_color_rgb(N.a, (uint32_t) strtoul(hex + 1, NULL, 16));
    }
}

static void find(int from_top)
{
    char words[400];
    snprintf(words, sizeof words, "%s", sx_entry_get(N.search));
    NewsAsk q = { .words = words, .cat = N.cat[N.at], .most = N.most };
    cards_free();
    N.found = news_find(N.list, &q, time(NULL));
    N.partly = q.partly;
    N.n = (int) sx_json_len(N.found);
    N.card = calloc((size_t) N.n + 1, sizeof *N.card);
    if (!N.card)
        N.n = 0;
    SxJson *voted = news_voted_load();
    for (int i = 0; i < N.n; i++)
        N.card[i].vote = news_voted(voted, str(sx_json_at(N.found, (size_t) i), "url"));
    sx_json_free(voted);
    colours();
    N.grid->hot = -1;
    int empty = !sx_json_len(N.list);
    sx_label_set(N.say, N.fetching ? _("Fetching …") : empty ? _("No news yet") : !N.n ? _("Nothing found")
                 : N.partly ? _("No entry has all these words. These have the most of them:") : "");
    sx_widget_show(N.say, N.fetching || empty || !N.n || N.partly);
    sx_widget_show(N.fetch, empty && !N.fetching);
    sx_window_relayout(N.win);
    if (from_top)
        sx_scroll_to(N.scroll, 0);
    sx_window_redraw(N.win);
}

static int stamp_now(struct timespec *t)
{
    char path[1100];
    struct stat st;
    news_dir(path, 1000);
    strcat(path, "/news.json");
    if (stat(path, &st) != 0)
        return 0;
    *t = st.st_mtim;
    news_feeds_path(path, sizeof path);
    if (stat(path, &st) == 0)                   /* the feeds were changed in slynxsys */
        t->tv_sec += st.st_mtim.tv_sec, t->tv_nsec += st.st_mtim.tv_nsec;
    return 1;
}

static void on_tab(SxWidget *w, void *data);

/* the categories as the feeds have them, in their order: tabs when they fit, else a dropdown */
static void categories(void)
{
    char was[80];
    snprintf(was, sizeof was, "%s", N.n_cats ? N.cat[N.at] : "");
    for (int i = 0; i < N.n_cats; i++)
        free(N.cat[i]);
    N.n_cats = 1, N.at = 0;
    N.cat[0] = strdup("");
    for (int i = 0; i < N.n_feeds; i++) {
        char all[200], *s = all, *one;
        snprintf(all, sizeof all, "%s", N.feed[i].cats);
        while (N.feed[i].on && (one = strsep(&s, ","))) {
            int k = 1;
            if (!*(one = sx_trim(one)) || news_cat_off(one))
                continue;
            while (k < N.n_cats && strcasecmp(N.cat[k], one))
                k++;
            if (k == N.n_cats && k < CATS)
                N.cat[N.n_cats++] = strdup(one);
        }
    }
    const char *name[CATS];
    for (int i = 0; i < N.n_cats; i++) {
        name[i] = i ? N.cat[i] : N_("All");
        if (!strcasecmp(N.cat[i], was))
            N.at = i;
    }
    if (N.tabs)
        sx_widget_destroy(N.tabs);
    if (N.drop)
        sx_widget_destroy(N.drop);
    N.tabs = sx_tabs_new(N.win, name, N.n_cats, N.at);
    N.drop = sx_dropdown_new(N.win, name, N.n_cats, N.at);
    sx_widget_on_change(N.tabs, on_tab, NULL);
    sx_widget_on_change(N.drop, on_tab, NULL);
}

static void load(void)
{
    sx_json_free(N.list);
    free(N.feed);
    N.list = news_load();
    N.n_feeds = news_feeds_load(&N.feed, NULL);
    stamp_now(&N.stamp);
    categories();
}

/* ---- the pictures: one after the other, those in sight first ---- */
static int card_y(int i)
{
    return N.edge + i / N.cols * (N.ch + N.gap);
}

static void next_picture(SxApp *a, void *data)
{
    (void) data;
    N.loader = 0;
    int top = N.scroll->offset, bottom = top + N.scroll->h, more = 0;
    for (int i = 0; i < N.n; i++) {
        Card *k = &N.card[i];
        int y = card_y(i), near = y + N.ch > top - N.scroll->h && y < bottom + N.scroll->h;
        if (!near && k->im) {                   /* far away: its memory back */
            sx_image_free(k->im);
            k->im = NULL;
            k->state = 0;
        }
        if (!near || k->state || more)
            continue;
        char path[1200];
        k->state = -1;
        if (news_picture(sx_json_at(N.found, (size_t) i), path, sizeof path) && (k->im = sx_image_load_cover(a, path, N.cw, N.ih)))
            k->state = 1;
        more = 1;
        sx_window_redraw(N.win);
    }
    if (more)
        N.loader = sx_after(a, 1, next_picture, NULL);
}

static void pictures_soon(void)
{
    if (!N.loader)
        N.loader = sx_after(N.a, 1, next_picture, NULL);
}

/* ---- drawing ---- */
/* s in at most lines lines, broken between words; the last one ends in … when there's more. Its height is always the same */
static void wrapped(SxCanvas *c, XftFont *f, const XftColor *col, int x, int y, int room, int lines, const char *s)
{
    int lh = sx_font_height(f);
    for (int l = 0; l < lines && *s; l++, y += lh) {
        if (l == lines - 1) {
            char fit[700];
            sx_text_fit(N.a, f, s, room, fit, sizeof fit);
            sx_text(c, f, col, x, y, fit);
            return;
        }
        int end = 0, len = 0;
        for (const char *p = s; *p;) {
            size_t w = strcspn(p, " ");
            int to = (int) (p + w - s);
            if (sx_text_width_n(N.a, f, s, to) > room)
                break;
            end = to;
            p += w + (p[w] == ' ');
            len = (int) (p - s);
        }
        if (!end) {                             /* one word wider than the card */
            do
                end++;
            while (s[end] && (((unsigned char) s[end] & 0xc0) == 0x80 || sx_text_width_n(N.a, f, s, end + 1) <= room));
            len = end;
        }
        sx_text_n(c, f, col, x, y, s, end);
        s += len;
    }
}

static XRenderColor shade(const XftColor *c, double by)
{
    XRenderColor r = c->color;
    r.red = (unsigned short) (r.red * by), r.green = (unsigned short) (r.green * by), r.blue = (unsigned short) (r.blue * by);
    return r;
}

static void card_box(int i, int *x, int *y)     /* in the grid */
{
    *x = N.edge + i % N.cols * (N.cw + N.gap);
    *y = card_y(i);
}

static int arrow_size(void)
{
    return sx_pt(N.a, 19.5);
}

static void when_text(time_t t, char *out, size_t n)
{
    struct tm tm, now;
    time_t today = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&today, &now);
    if (tm.tm_year == now.tm_year && tm.tm_yday == now.tm_yday)
        sx_strftime(out, n, sx_hours12() ? "%I:%M %p" : "%H:%M", &tm);
    else {
        char fmt[40];
        sx_date_format(fmt, sizeof fmt, SX_DATE_SHORT);
        sx_strftime(out, n, fmt, &tm);
    }
}

static void arrow(SxCanvas *c, int x, int y, int up, int lit, int hot)
{
    SxTheme *t = &N.a->theme;
    int s = arrow_size();
    double m = x + s / 2.0, r = s * 0.24, cy = y + s / 2.0;
    if (hot)
        sx_rrect(c, &t->bg, x, y, s, s, sx_line_px(N.a, 4));
    const XftColor *col = lit ? up ? &t->accent : &t->danger : hot ? &t->fg : &t->dim;
    if (up)
        sx_triangle(c, col, m - r, cy + r * 0.7, m + r, cy + r * 0.7, m, cy - r * 0.8);
    else
        sx_triangle(c, col, m - r, cy - r * 0.7, m + r, cy - r * 0.7, m, cy + r * 0.8);
}

static void paint_card(SxCanvas *c, int i, int x, int y)
{
    SxApp *a = N.a;
    SxTheme *t = &a->theme;
    const SxJson *o = sx_json_at(N.found, (size_t) i), *also = sx_json_get(o, "also"), *cats = sx_json_get(o, "cats");
    Card *k = &N.card[i];
    int hot = N.grid->hot == i, p = sx_space(a, SX_INSIDE), bw = sx_line_px(a, 1);
    sx_fill(c, hot ? &t->accent : &t->border, x, y, N.cw, N.ch);
    sx_fill(c, &t->surface, x + bw, y + bw, N.cw - 2 * bw, N.ch - 2 * bw);
    int iw = N.cw - 2 * bw, ih = N.ih - bw, ix = x + bw, iy = y + bw;
    if (k->im) {
        sx_canvas_clip(c, ix, iy, iw, ih);
        sx_image_cover(k->im, c->pic, ix, iy, iw, ih, 100);
        sx_canvas_unclip(c);
    } else {
        Picture g = sx_gradient_new(a->dpy, iw, ih, 135, 0, shade(&k->colour, 1), shade(&k->colour, 0.45));
        XRenderComposite(a->dpy, PictOpSrc, g, None, c->pic, 0, 0, 0, 0, ix, iy, (unsigned) iw, (unsigned) ih);
        XRenderFreePicture(a->dpy, g);
        if (k->state < 0) {                     /* who writes, black or white: whichever reads better in the middle */
            char mid[8], fit[100];
            XRenderColor m = shade(&k->colour, 0.72);
            snprintf(mid, sizeof mid, "#%02x%02x%02x", m.red >> 8, m.green >> 8, m.blue >> 8);
            XftColor ink = sx_color_rgb(a, sx_contrast("#ffffff", mid) >= sx_contrast("#000000", mid) ? 0xffffff : 0);
            sx_text_fit(a, a->font_heading, str(o, "source"), iw - 2 * p, fit, sizeof fit);
            sx_text(c, a->font_heading, &ink, ix + (iw - sx_text_width(a, a->font_heading, fit)) / 2,
                    iy + (ih - sx_font_height(a->font_heading)) / 2, fit);
        }
    }
    int tx = x + p, room = N.cw - 2 * p, ty = y + N.ih + sx_space(a, SX_TO_LABEL), small = sx_font_height(a->font_small);
    wrapped(c, a->font_bold, &t->fg, tx, ty, room, 3, str(o, "title"));
    ty += 3 * sx_font_height(a->font_bold) + sx_space(a, SX_ROW);
    wrapped(c, a->font_small, &t->dim, tx, ty, room, 3, str(o, "teaser"));
    ty += 3 * small + sx_space(a, SX_ROW);
    if (sx_json_len(also)) {
        char all[300] = "", line[400], fit[300];
        for (size_t s = 0; s < sx_json_len(also); s++) {
            size_t l = strlen(all);
            snprintf(all + l, sizeof all - l, "%s%s", l ? ", " : "", sx_json_str_or(sx_json_at(also, s), ""));
        }
        /* TRANSLATORS: other media that have the same story: "also: France 24, The Hill" */
        snprintf(line, sizeof line, _("also: %s"), all);
        sx_text_fit(a, a->font_small, line, room, fit, sizeof fit);
        sx_text(c, a->font_small, &t->fg, tx, ty, fit);
    }
    ty += small + sx_space(a, SX_ROW);
    int as = arrow_size(), left = room - 2 * as - p;
    double r = small * 0.3;
    char when[60], line[300], fit[300];
    sx_circle(c, &k->colour, tx + r, ty + small / 2.0, r);
    sx_text_fit(a, a->font_small, str(o, "source"), left - (int) (3 * r), fit, sizeof fit);
    sx_text(c, a->font_small, &t->fg, tx + (int) (3 * r), ty, fit);
    ty += small;
    when_text((time_t) sx_json_int(sx_json_get(o, "time"), 0), when, sizeof when);
    snprintf(line, sizeof line, "%s", when);
    for (size_t s = 0; s < sx_json_len(cats); s++) {
        size_t l = strlen(line);
        snprintf(line + l, sizeof line - l, "%s%s", s ? ", " : " · ", sx_tr(sx_json_str_or(sx_json_at(cats, s), "")));
    }
    sx_text_fit(a, a->font_small, line, left, fit, sizeof fit);
    sx_text(c, a->font_small, &t->dim, tx, ty, fit);
    int ax = x + N.cw - p / 2 - 2 * as, ay = y + N.ch - p / 2 - as;
    arrow(c, ax, ay, 1, k->vote > 0, hot && N.grid->part == PART_UP);
    arrow(c, ax + as, ay, 0, k->vote < 0, hot && N.grid->part == PART_DOWN);
}

static void grid_paint(SxWidget *w, SxCanvas *c)
{
    int waits = 0;
    for (int i = 0; i < N.n; i++) {
        int x, y;
        card_box(i, &x, &y);
        if (y + N.ch < N.scroll->offset || y > N.scroll->offset + N.scroll->h)
            continue;
        waits |= !N.card[i].state;
        paint_card(c, i, w->x + x, w->y + y);
    }
    if (waits)
        pictures_soon();
}

/* ---- the mouse ---- */
static int card_at(int x, int y, int *part)
{
    *part = PART_CARD;
    for (int i = 0; i < N.n; i++) {
        int cx, cy, as = arrow_size(), p = sx_space(N.a, SX_INSIDE);
        card_box(i, &cx, &cy);
        if (x < cx || x >= cx + N.cw || y < cy || y >= cy + N.ch)
            continue;
        int ax = cx + N.cw - p / 2 - 2 * as, ay = cy + N.ch - p / 2 - as;
        if (y >= ay && x >= ax && x < ax + 2 * as && y < ay + as)
            *part = x < ax + as ? PART_UP : PART_DOWN;
        return i;
    }
    return -1;
}

static void grid_motion(SxWidget *w, int x, int y)
{
    int part, i = w->hover ? card_at(x, y, &part) : (part = PART_CARD, -1);
    if (i == N.grid->hot && part == N.grid->part)
        return;
    N.grid->hot = i;
    N.grid->part = part;
    sx_widget_redraw(w);
    if (i >= 0 && part != PART_CARD) {
        const SxJson *o = sx_json_at(N.found, (size_t) i), *cats = sx_json_get(o, "cats");
        char where[300] = "", tip[500];
        snprintf(where, sizeof where, "%s", N.at ? sx_tr(N.cat[N.at]) : "");
        for (size_t s = 0; !N.at && s < sx_json_len(cats); s++) {
            size_t l = strlen(where);
            snprintf(where + l, sizeof where - l, "%s%s", l ? ", " : "", sx_tr(sx_json_str_or(sx_json_at(cats, s), "")));
        }
        /* TRANSLATORS: a medium, a category: "More from BBC World in Science" */
        snprintf(tip, sizeof tip, part == PART_UP ? _("More from %s in %s") : _("Less from %s in %s"), str(o, "source"), where);
        int cx, cy, as = arrow_size(), p = sx_space(N.a, SX_INSIDE);
        card_box(i, &cx, &cy);
        sx_tip(w, w->x + cx + N.cw - p / 2 - (part == PART_UP ? 2 : 1) * as, w->y + cy + N.ch - p / 2 - as, as, as, tip);
    } else
        sx_tip_hide();
}

static void open_card(int i)
{
    const char *u = i >= 0 && i < N.n ? str(sx_json_at(N.found, (size_t) i), "url") : "";
    if (strncasecmp(u, "http://", 7) && strncasecmp(u, "https://", 8))
        return;
    char *argv[] = { "xdg-open", (char *) u, NULL };
    sx_spawn(argv, NULL);
}

static void m_open(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    open_card(N.menu_card);
}

static void m_copy(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    if (N.menu_card >= 0 && N.menu_card < N.n)
        sx_clip_set(N.a, str(sx_json_at(N.found, (size_t) N.menu_card), "url"), 0);
}

static void fetched(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) out; (void) data;
    N.fetching = 0;
    load();
    find(1);
}

static void fetch(void)
{
    char self[1100];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (N.fetching || k <= 0)
        return;
    self[k] = 0;
    char *argv[] = { self, "--fetch", NULL };
    if (sx_run_async(N.a, argv, NULL, NULL, SX_RUN_QUIET, fetched, NULL) < 0)
        return;
    N.fetching = 1;
    sx_label_set(N.say, _("Fetching …"));
    sx_widget_show(N.say, 1);
    sx_widget_show(N.fetch, 0);
    sx_window_relayout(N.win);
}

static void m_fetch(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    fetch();
}

static void m_feeds(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    char *argv[] = { "slynxsys", "--page", "programs/slynxnews", NULL };
    sx_spawn(argv, NULL);
}

static void on_fetch(SxWidget *w, void *data)
{
    (void) w; (void) data;
    fetch();
}

static void grid_press(SxWidget *w, int x, int y, int button)
{
    int part, i = card_at(x, y, &part);
    sx_window_focus(w->win, w);
    if (button == 3) {
        SxMenu *m = sx_menu_new(N.a);
        N.menu_card = i;
        if (i >= 0) {
            sx_menu_add(m, _("Open"), m_open, NULL);
            sx_menu_add(m, _("Copy address"), m_copy, NULL);
            sx_menu_add_separator(m);
        }
        sx_menu_add(m, _("Fetch now"), m_fetch, NULL);
        sx_menu_add(m, _("Feeds…"), m_feeds, NULL);
        sx_menu_popup_at_pointer(m, 1);
    }
}

static void grid_release(SxWidget *w, int x, int y, int inside)
{
    int part, i = card_at(x, y, &part);
    if (!inside || i < 0)
        return;
    if (part == PART_CARD) {
        open_card(i);
        return;
    }
    N.card[i].vote = news_vote(sx_json_at(N.found, (size_t) i), N.cat[N.at], part == PART_UP ? 1 : -1);
    stamp_now(&N.stamp);                        /* the vote is in the list of links: no reason to read all anew */
    sx_widget_redraw(w);
}

static int grid_height(void)
{
    int rows = N.cols ? (N.n + N.cols - 1) / N.cols : 0;
    return rows ? 2 * N.edge + rows * N.ch + (rows - 1) * N.gap : 0;
}

static void grid_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = sx_pt(N.a, 300);
    *height = grid_height();
}

static const SxClass GRID = { .name = "news", .paint = grid_paint, .size = grid_size, .press = grid_press, .release = grid_release,
                              .motion = grid_motion, .swipe = 1 };

/* ---- the window ---- */
static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int e = sx_space(a, SX_EDGE), between = sx_space(a, SX_BETWEEN), row = sx_space(a, SX_ROW), y = row, tw, th, sw, sh, dw, dh;
    N.edge = e, N.gap = between;
    sx_widget_size(N.tabs, &tw, &th);
    sx_widget_size(N.search, &sw, &sh);
    sx_widget_size(N.drop, &dw, &dh);
    sw = sx_pt(a, 165);
    int room = w->w - 2 * e - sw - between, tabs = tw <= room, h = th > sh ? th : sh;
    if (!tabs && dw > room) {                   /* narrow: the search field gives way, not the category's name */
        int least = sx_pt(a, 60);
        sw = w->w - 2 * e - between - dw < least ? least : w->w - 2 * e - between - dw;
        room = w->w - 2 * e - sw - between;
    }
    sx_widget_show(N.tabs, tabs);
    sx_widget_show(N.drop, !tabs);
    if (tabs)
        sx_widget_place(N.tabs, e, y, room, h);
    else
        sx_widget_place(N.drop, e, y + (h - dh) / 2, dw < room ? dw : room, dh);
    sx_widget_place(N.search, w->w - e - sw, y + (h - sh) / 2, sw, sh);
    y += h + row;
    if (N.say->visible) {
        int lw, lh;
        sx_widget_size(N.say, &lw, &lh);
        sx_widget_place(N.say, e, y + row, w->w - 2 * e, lh);
        y += lh + 2 * row;
    }
    if (N.fetch->visible) {
        int bw, bh;
        sx_widget_size(N.fetch, &bw, &bh);
        sx_widget_place(N.fetch, e, y + row, bw, bh);
        y += bh + 2 * row;
    }
    int least = sx_pt(a, 210), bar = sx_pt(a, 9), wide = w->w - 2 * e - bar, was = N.cw;
    N.cols = (wide + N.gap) / (least + N.gap);
    N.cols = N.cols < 1 ? 1 : N.cols > 4 ? 4 : N.cols;
    N.cw = (wide - (N.cols - 1) * N.gap) / N.cols;
    if (N.cw > sx_pt(a, 345))                   /* a very wide window: more edge, not giant cards */
        N.cw = sx_pt(a, 345), N.edge = (w->w - bar - N.cols * N.cw - (N.cols - 1) * N.gap) / 2;
    N.ih = N.cw * 9 / 16;
    int small = sx_font_height(a->font_small);
    N.ch = N.ih + sx_space(a, SX_TO_LABEL) + 3 * sx_font_height(a->font_bold) + 6 * small + 3 * row + sx_space(a, SX_INSIDE);
    if (was != N.cw)                            /* pictures are read for a size */
        for (int i = 0; i < N.n; i++) {
            if (N.card[i].im)
                sx_image_free(N.card[i].im);
            N.card[i].im = NULL, N.card[i].state = 0;
        }
    sx_scroll_area(N.scroll, 0, y, w->w, w->h - y);
    sx_scroll_content(N.scroll, grid_height());
    sx_scroll_place(N.scroll, &N.grid->base, 0, 0, w->w - bar, grid_height() > w->h - y ? grid_height() : w->h - y);
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    int i = w == N.tabs ? sx_tabs_get(w) : sx_dropdown_get(w);
    if (i < 0 || i >= N.n_cats || i == N.at)
        return;
    N.at = i;
    if (w == N.tabs)
        sx_dropdown_set(N.drop, i);
    else
        sx_tabs_set(N.tabs, i);
    N.most = PAGE;
    find(1);
}

static void typed_out(SxApp *a, void *data)
{
    (void) a; (void) data;
    N.typed = 0;
    N.most = PAGE;
    find(1);
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (N.typed)
        sx_after_cancel(N.a, N.typed);
    N.typed = sx_after(N.a, 200, typed_out, NULL);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) data;
    int page = N.scroll->h - sx_pt(N.a, 30), to = N.scroll->offset;
    if ((state & ControlMask) && (ks == XK_f || ks == XK_F)) {
        sx_window_focus(w, N.search);
        return 1;
    }
    if (ks == XK_F5) {
        fetch();
        return 1;
    }
    if (ks == XK_Escape && *sx_entry_get(N.search)) {
        sx_entry_set(N.search, "");
        on_search(N.search, NULL);
        return 1;
    }
    if (ks == XK_Prior)
        to -= page;
    else if (ks == XK_Next)
        to += page;
    else if (w->focus != &N.grid->base)
        return 0;
    else if (ks == XK_Up || ks == XK_Down)
        to += (ks == XK_Up ? -1 : 1) * sx_pt(N.a, 45);
    else if (ks == XK_space)
        to += (state & ShiftMask ? -1 : 1) * page;
    else if (ks == XK_Home)
        to = 0;
    else if (ks == XK_End)
        to = grid_height();
    else
        return 0;
    sx_scroll_to(N.scroll, to);
    return 1;
}

/* twice a second: the end is near, more cards; every 5 seconds: cron brought news, or the feeds were changed (only at the top: nothing moves away
 * from somebody who reads) */
static void tick(SxApp *a, void *data)
{
    static int beat;
    (void) data;
    if (N.n == N.most && N.scroll->offset + 2 * N.scroll->h > grid_height()) {
        N.most += PAGE;
        find(0);
    }
    struct timespec t;
    if (++beat % 10 == 0 && !N.fetching && !N.scroll->offset && stamp_now(&t) &&
        (t.tv_sec != N.stamp.tv_sec || t.tv_nsec != N.stamp.tv_nsec)) {
        load();
        find(1);
    }
    sx_after(a, 500, tick, NULL);
}

static void on_theme(SxApp *a, void *data)
{
    (void) a; (void) data;
    colours();
    sx_window_relayout(N.win);
}

static void asked(char *line)
{
    (void) line;
    sx_window_present(N.win);
}

int window_main(void)
{
    if (sx_one_ask("slynxnews", "show"))
        return 0;
    SxApp *a = N.a = sx_open();
    if (!a)
        return 1;
    setlocale(LC_TIME, "");
    double ww, wh;
    sx_big_window(a, &ww, &wh);
    N.win = sx_window_new(a, "slynxnews", ww, wh, 300, 330, paint, NULL, NULL);
    if (!N.win || !(N.grid = calloc(1, sizeof *N.grid)))
        return 1;
    sx_window_main(N.win);
    N.most = PAGE;
    N.cols = 1;
    N.scroll = sx_scroll_new(N.win);
    N.search = sx_entry_new(N.win, "", _("Search"));
    sx_entry_search(N.search, 1);
    sx_entry_clearable(N.search, 1);
    sx_entry_live(N.search, 1);
    sx_widget_on_change(N.search, on_search, NULL);
    N.say = sx_label_new(N.win, "", SX_LABEL_DIM);
    N.fetch = sx_button_new(N.win, _("Fetch now"), SX_BUTTON_ACCENT);
    sx_widget_on_change(N.fetch, on_fetch, NULL);
    N.grid->base.cls = &GRID;
    N.grid->base.visible = N.grid->base.focusable = 1;
    N.grid->hot = -1;
    sx_window_add(N.win, &N.grid->base);
    load();
    N.win->layout = layout;
    N.win->on_key = on_key;
    a->on_theme = on_theme;
    find(1);
    sx_window_focus(N.win, &N.grid->base);
    sx_one_listen(a, "slynxnews", asked);
    sx_after(a, 500, tick, NULL);
    sx_main(a);
    return 0;
}
