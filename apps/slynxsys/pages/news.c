/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs → slynxnews: the switch (cron runs slynxnews --fetch), how often, the categories as pills, under them the links of the one chosen:
 * on or off, edit, their rank in the voting. A new link: pasted, the pills it belongs to clicked, Add. A category is there
 * as long as a link has it; deleted, its links without another one go to General. The list
 * itself is feeds.json (apps/news/feeds.c), opened in slynxedit. The crontab is slynxnews' own work (--cron-sync). */
#define _GNU_SOURCE
#include "../sys.h"
#include "../../news/news.h"
#include <X11/keysym.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CATS 60
#define SILENT (30 * 86400L)            /* nothing new for so long: is it still alive? */

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *pills, *belongs, *link, *cat_on, *cat_del, *list, *last, *fetch;
    NewsFeed *f;
    char cat[CATS][80];
    signed char off[CATS], in[CATS];    /* in: the new link belongs to it */
    int *row;                           /* the list's rows: which feed */
    int n_cats, n_all, tab, rows, n, bad, fetching;    /* from n_cats to n_all: new ones, no link has them yet; bad: the line of the file that can't be read */
    char deleting[80];                  /* the category asked about */
    struct timespec stamp;              /* the file as it was read */
} P;

static struct {
    SysDialog *d;
    int feed;
    SxWidget *name, *url, *automatic;
    signed char in[CATS], was[CATS];    /* the categories it's in, as P.cat; as the window opened */
    SxColorField *colour;
    char number[16];                    /* its hue while the colour is automatic */
} W;

/* slynxnews beside slynxsys: the build's own while it is tried out, else the installed one */
static char *news(void)
{
    static char path[PATH_MAX];
    ssize_t k = readlink("/proc/self/exe", path, sizeof path - 1);
    if (k > 0) {
        path[k] = 0;
        char *slash = strrchr(path, '/');
        if (slash && (size_t) (slash - path) + sizeof "/slynxnews" <= sizeof path) {
            strcpy(slash, "/slynxnews");
            if (access(path, X_OK) == 0)
                return path;
        }
    }
    return SLYNX_BINDIR "/slynxnews";
}

static void when(time_t t, char *out, size_t n)
{
    struct tm tm, today;
    time_t now = time(NULL);
    char day[40], fmt[80];
    const char *clock = sx_hours12() ? "%I:%M %p" : "%H:%M";
    localtime_r(&t, &tm);
    localtime_r(&now, &today);
    sx_date_format(day, sizeof day, SX_DATE_SHORT);
    if (tm.tm_year == today.tm_year && tm.tm_yday == today.tm_yday)
        snprintf(fmt, sizeof fmt, "%s", clock);
    else
        snprintf(fmt, sizeof fmt, tm.tm_year == today.tm_year ? "%s, %s" : "%s %%Y", day, clock);
    sx_strftime(out, n, fmt, &tm);
}

static void show_last(void)
{
    char dir[1000], path[1100], at[80], t[200] = "";
    struct stat st;
    news_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/news.json", dir);
    if (P.fetching)
        snprintf(t, sizeof t, "%s", _("Fetching …"));
    else if (stat(path, &st) == 0) {
        SxJson *j = sx_json_read_file(path, NULL);
        when(st.st_mtime, at, sizeof at);
        snprintf(t, sizeof t, _("Last: %s, %d entries"), at, (int) sx_json_len(j));
        sx_json_free(j);
    }
    sx_label_set(P.last, t);
    sx_widget_disable(P.fetch, P.fetching);
}

/* ---- the list ---- */
static int in_cat(const NewsFeed *f, const char *cat)
{
    return !f->gone && news_cat_in(f->cats, cat);
}

static int cat_at(const char *name)     /* also by its name in this language */
{
    for (int here = 0; here < 2; here++)
        for (int k = 0; k < P.n_all; k++)
            if (!strcasecmp(here ? sx_tr(P.cat[k]) : P.cat[k], name))
                return k;
    return -1;
}

/* the categories the links have, in their order; what is clicked for a new link stays. fresh: on & off as saved, else as set here */
static void categories(int fresh)
{
    static char cat[CATS][80];
    signed char off[CATS], in[CATS];
    char open[80] = "";
    int n = P.n_all;
    memcpy(cat, P.cat, sizeof cat);
    memcpy(off, P.off, sizeof off);
    memcpy(in, P.in, sizeof in);
    if (P.tab < P.n_cats)
        snprintf(open, sizeof open, "%s", P.cat[P.tab]);
    P.n_cats = P.n_all = P.tab = 0;
    for (int i = 0; i < P.n + n; i++) {     /* after the links' the new ones */
        char all[200], *s = all, *one;
        if (i == P.n)
            P.n_cats = P.n_all;
        if (i < P.n && P.f[i].gone)
            continue;
        snprintf(all, sizeof all, "%s", i < P.n ? P.f[i].cats : cat[i - P.n]);
        while ((one = strsep(&s, ","))) {
            int k = 0, was = 0;
            one = sx_trim(one);
            while (k < P.n_all && strcasecmp(P.cat[k], one))
                k++;
            while (was < n && strcasecmp(cat[was], one))
                was++;
            if (!*one || k < P.n_all || k == CATS || (i >= P.n && !in[was]))
                continue;
            snprintf(P.cat[k], sizeof P.cat[0], "%s", one);
            P.off[k] = was < n && !fresh ? off[was] : (signed char) news_cat_off(one);
            P.in[k] = was < n ? in[was] : 0;
            P.n_all++;
        }
    }
    if (!n)
        P.n_cats = P.n_all;
    for (int k = 0; k < P.n_cats; k++)      /* gone: the first */
        if (!strcasecmp(P.cat[k], open))
            P.tab = k;
}

static int votes_of(int feed)
{
    return news_feed_votes(&P.f[feed], P.cat[P.tab]);
}

static int by_votes(const void *a, const void *b)
{
    int x = *(const int *) a, y = *(const int *) b, d = votes_of(y) - votes_of(x);
    return d ? d : x - y;
}

static void show(int feed)              /* the open category's links, the best voted first; feed: chosen */
{
    SxApp *a = form_window(P.form)->app;
    char (*text)[1300] = calloc((size_t) P.n + 1, sizeof *text);
    const char **row = calloc((size_t) P.n + 1, sizeof *row);
    int selected = -1;
    time_t now = time(NULL);
    SxJson *state = news_state();
    free(P.row);
    P.row = calloc((size_t) P.n + 1, sizeof *P.row);
    P.rows = 0;
    for (int i = 0; P.row && P.tab < P.n_cats && i < P.n; i++)
        if (in_cat(&P.f[i], P.cat[P.tab]))
            P.row[P.rows++] = i;
    if (P.rows)
        qsort(P.row, (size_t) P.rows, sizeof *P.row, by_votes);
    for (int k = 0; text && row && k < P.rows; k++) {
        const NewsFeed *f = &P.f[P.row[k]];
        int v = votes_of(P.row[k]);
        char votes[60] = "";
        if (v)
            snprintf(votes, sizeof votes, "%d.   %+d", k + 1, v);
        snprintf(text[k], sizeof text[0], "   \t%s\t%s\t%s\t%s", f->on ? _("On") : _("Off"), f->name, votes, f->url);
        row[k] = text[k];
        if (P.row[k] == feed)
            selected = k;
    }
    if (text && row)
        sx_list_set_items(P.list, row, P.rows, selected);
    for (int k = 0; text && row && k < P.rows; k++) {
        const NewsFeed *f = &P.f[P.row[k]];
        const SxJson *s = sx_json_get(state, f->url);
        time_t newest = (time_t) sx_json_int(sx_json_get(s, "newest"), 0);
        const char *const icons[] = { "system-shutdown", "document-edit" };
        const char *const tips[] = { f->on ? N_("Switch off") : N_("Switch on"), N_("Edit…") };
        char hex[8];
        news_colour(a, f->colour, hex);
        XftColor c = sx_color_rgb(a, (uint32_t) strtoul(hex + 1, NULL, 16));
        if (f->on)
            sx_list_row_tint(P.list, k, &c.color, 1);
        if (f->on && (*sx_json_str_or(sx_json_get(s, "error"), "") || (newest && now - newest > SILENT)))
            sx_list_row_mark(P.list, k, SX_MARK_WARN);
        sx_list_row_actions(P.list, k, icons, tips, 2);
    }
    free(row);
    free(text);
    sx_json_free(state);
    if (P.tab < P.n_cats)
        sx_check_set(P.cat_on, !P.off[P.tab]);
    sx_widget_disable(P.cat_del, P.tab >= P.n_cats || !strcasecmp(P.cat[P.tab], NEWS_GENERAL));
    sx_window_relayout(form_window(P.form));
}

/* the categories as pills, in as many lines as they need */
typedef struct {
    SxWidget base;
    int hot, adds;                      /* adds: "+ New" behind them */
    signed char *in;                    /* those a link belongs to; NULL: the one shown */
} Pills;

static int pills_n(const Pills *p)
{
    return p->in ? P.n_all + p->adds : P.n_cats;
}

static const char *pill_text(int i)
{
    return i < P.n_all ? sx_tr(P.cat[i]) : _("+ New");
}

/* where pill i is at this width; all: the height of all of them */
static void pill_box(const Pills *p, SxApp *a, int width, int i, XRectangle *box, int *all)
{
    int x = 0, y = 0, h = sx_font_height(a->font) + 2 * sx_space(a, SX_ROW), gap = sx_space(a, SX_TO_LABEL);
    for (int c = 0; c < pills_n(p); c++) {
        int w = sx_text_width(a, a->font, pill_text(c)) + 2 * sx_space(a, SX_BETWEEN);
        if (x && x + w > width)
            x = 0, y += h + gap;
        if (c == i && box)
            *box = (XRectangle) { (short) x, (short) y, (unsigned short) w, (unsigned short) h };
        x += w + gap;
    }
    if (all)
        *all = y + h;
}

static void pills_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    const Pills *p = (Pills *) w;
    for (int i = 0; i < pills_n(p); i++) {
        XRectangle b;
        pill_box(p, a, w->w, i, &b, NULL);
        int on = p->in ? i < P.n_all && p->in[i] : i == P.tab, hot = w->hover && p->hot == i;
        sx_rrect_border(c, on ? &t->accent : &t->surface, on || hot || (w->focus && w->win->keyboard) ? &t->accent : &t->border,
                        w->x + b.x, w->y + b.y, b.width, b.height, b.height / 2, sx_line_px(a, 1));
        sx_text(c, a->font, on ? &t->accent_text : i < P.n_all && P.off[i] ? &t->disabled : &t->fg, w->x + b.x + sx_space(a, SX_BETWEEN),
                w->y + b.y + sx_space(a, SX_ROW), pill_text(i));
    }
}

static int pills_height(SxWidget *w, int width)
{
    int h;
    pill_box((Pills *) w, w->win->app, width, 0, NULL, &h);
    return h;
}

static void pills_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 300);
    *height = pills_height(w, w->w > 0 ? w->w : *width);
}

static int pill_at(SxWidget *w, int x, int y)
{
    for (int i = 0; i < pills_n((Pills *) w); i++) {
        XRectangle b;
        pill_box((Pills *) w, w->win->app, w->w, i, &b, NULL);
        if (x >= b.x && x < b.x + b.width && y >= b.y && y < b.y + b.height)
            return i;
    }
    return -1;
}

static void pick(int i)
{
    if (i < 0 || i >= P.n_cats || i == P.tab)
        return;
    P.tab = i;
    show(-1);
}

static void new_answer(int button, const char *text, void *data)
{
    (void) data;
    char name[80];
    if (button != 1 || !sys_form_is(P.form, P.token))
        return;
    if (W.d) {                          /* opened meanwhile: it shows the categories as they are */
        sys_dialog_raise(W.d);
        return;
    }
    news_cut(name, sizeof name, text);
    for (char *p = name; *p; p++)
        if (*p == ',')
            *p = ' ';
    const char *one = sx_trim(name);
    int k = cat_at(one);
    if (!*one || (k < 0 && P.n_all == CATS))
        return;
    if (k < 0) {
        k = P.n_all++;
        snprintf(P.cat[k], sizeof P.cat[0], "%s", strcasecmp(one, sx_tr(NEWS_GENERAL)) ? one : NEWS_GENERAL);
        P.off[k] = 0;
    }
    P.in[k] = 1;                        /* one there is: clicked */
    sx_window_relayout(form_window(P.form));
}

static void pills_press(SxWidget *w, int x, int y, int button)
{
    Pills *p = (Pills *) w;
    int i = button == 1 ? pill_at(w, x, y) : -1;
    if (!p->in)
        pick(i);
    else if (i >= P.n_all) {
        const char *const B[] = { _("Cancel"), _("Create") };
        if (W.d)                        /* its window counts the categories as they are */
            sys_dialog_raise(W.d);
        else
            sx_ask_text(sys_app(), form_window(P.form), _("New category"), _("Its name:"), "", -1, B, 2, new_answer, NULL);
    } else if (i >= 0) {
        p->in[i] = !p->in[i];
        sx_widget_redraw(w);
    }
}

static void pills_motion(SxWidget *w, int x, int y)
{
    int i = w->hover ? pill_at(w, x, y) : -1;
    if (i != ((Pills *) w)->hot) {
        ((Pills *) w)->hot = i;
        sx_widget_redraw(w);
    }
}

static int pills_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (((Pills *) w)->in || (ks != XK_Left && ks != XK_Right))
        return 0;
    pick(P.tab + (ks == XK_Left ? -1 : 1));
    return 1;
}

static const SxClass PILLS = { .name = "news categories", .paint = pills_paint, .size = pills_size, .press = pills_press,
                               .motion = pills_motion, .key = pills_key, .height_for = pills_height };

static SxWidget *pills_new(SxWindow *win, signed char *in, int adds)
{
    Pills *p = calloc(1, sizeof *p);
    if (!p)
        return NULL;
    p->base.cls = &PILLS;
    p->base.visible = 1;
    p->base.focusable = !in;
    p->in = in;
    p->adds = adds;
    p->hot = -1;
    sx_window_add(win, &p->base);
    return &p->base;
}

static void on_cat(SxWidget *w, void *data)
{
    (void) data;
    if (P.tab < P.n_cats)
        P.off[P.tab] = !sx_check_get(w);
    sx_widget_redraw(P.pills);
    form_changed(P.form);
}

/* the categories marked, as a link has them: "a, b" */
static void marked(const signed char *in, char *out, size_t n)
{
    *out = 0;
    for (int c = 0; c < P.n_all; c++) {
        size_t l = strlen(out);
        if (in[c] && l + strlen(P.cat[c]) + 3 < n)
            snprintf(out + l, n - l, "%s%s", l ? ", " : "", P.cat[c]);
    }
}

static void delete_answer(int button, void *data)
{
    (void) data;
    int k = button == 1 && sys_form_is(P.form, P.token) && !W.d ? cat_at(P.deleting) : -1, moved = 0;
    if (k < 0 || k >= P.n_cats)
        return;
    for (int i = 0; i < P.n; i++) {
        char left[200] = "", all[200], *s = all, *one;
        if (!in_cat(&P.f[i], P.cat[k]))
            continue;
        snprintf(all, sizeof all, "%s", P.f[i].cats);
        while ((one = strsep(&s, ","))) {
            size_t l = strlen(left);
            if (strcasecmp(one = sx_trim(one), P.cat[k]))
                snprintf(left + l, sizeof left - l, "%s%s", l ? ", " : "", one);
        }
        if (!*left) {
            moved = 1;
            if (P.off[k])               /* it wasn't fetched: it isn't in General either */
                P.f[i].on = 0;
        }
        news_feed_cats(&P.f[i], left);
    }
    P.in[k] = 0;
    categories(0);
    for (int c = 0; moved && c < P.n_cats; c++)     /* shown where they went */
        if (!strcasecmp(P.cat[c], NEWS_GENERAL))
            P.tab = c;
    show(-1);
    form_changed(P.form);
}

static void on_cat_delete(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char q[400];
    int only = 0;
    const char *const B[] = { _("Cancel"), _("Delete") };
    if (P.tab >= P.n_cats)
        return;
    if (W.d) {
        sys_dialog_raise(W.d);
        return;
    }
    for (int i = 0; i < P.n; i++)
        only += in_cat(&P.f[i], P.cat[P.tab]) && !strchr(P.f[i].cats, ',');
    snprintf(P.deleting, sizeof P.deleting, "%s", P.cat[P.tab]);
    /* TRANSLATORS: a category of slynxnews, then how many links; General is the category for links without another one */
    snprintf(q, sizeof q, _("Delete the category “%s”? Its votes go too. Links that are in no other category move to General: %d"),
             sx_tr(P.deleting), only);
    sx_ask(sys_app(), form_window(P.form), _("Delete category"), q, B, 2, delete_answer, NULL);
}

/* ---- one link's window ---- */
static void gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    if (W.colour)
        sx_color_field_free(W.colour);
    memset(&W, 0, sizeof W);
}

static void colour_shown(void)
{
    if (sx_check_get(W.automatic)) {
        char hex[8];
        news_colour(sys_app(), W.number, hex);
        sx_color_field_set(W.colour, hex);
    }
}

static void on_automatic(SxWidget *w, void *data)
{
    (void) w; (void) data;
    colour_shown();
}

static void on_colour(SxColorField *c, void *data)
{
    (void) c; (void) data;
    sx_check_set(W.automatic, 0);       /* chosen by hand */
}

static int address_ok(const char *u)
{
    return (!strncasecmp(u, "https://", 8) || !strncasecmp(u, "http://", 7)) && strlen(u) > 10 && !u[strcspn(u, " \t\"<>")];
}

static void on_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    NewsFeed f = P.f[W.feed];
    char name[1100], url[1100];
    snprintf(name, sizeof name, "%s", sx_entry_get(W.name));
    snprintf(url, sizeof url, "%s", sx_entry_get(W.url));
    if (!address_ok(sx_trim(url)) || strlen(sx_trim(url)) >= sizeof f.url) {
        sys_dialog_status(W.d, _("The address begins with https:// or http://"));
        return;
    }
    for (int i = 0; i < P.n; i++)
        if (i != W.feed && !P.f[i].gone && !strcmp(P.f[i].url, url)) {
            sys_dialog_status(W.d, _("This link is in the list already."));
            return;
        }
    sx_trim(name);
    if (*name && strcmp(name, f.name)) {
        news_cut(f.name, sizeof f.name, name);
        f.named = 1;
    }
    snprintf(f.url, sizeof f.url, "%.999s", url);
    snprintf(f.colour, sizeof f.colour, "%s", sx_check_get(W.automatic) ? W.number : sx_color_field_get(W.colour));
    if (memcmp(W.in, W.was, sizeof W.in)) {
        char cats[200];
        marked(W.in, cats, sizeof cats);
        news_feed_cats(&f, cats);
    }
    P.f[W.feed] = f;
    int feed = W.feed;
    sys_dialog_close(W.d);
    categories(0);
    for (int c = 0; c < P.n_cats && !in_cat(&f, P.cat[P.tab]); c++)      /* not in the open one any more: where it is */
        if (in_cat(&f, P.cat[c]))
            P.tab = c;
    show(feed);
    form_changed(P.form);
}

static void on_delete(SxWidget *w, void *data)
{
    (void) w; (void) data;
    P.f[W.feed].gone = 1;
    sys_dialog_close(W.d);
    categories(0);
    show(-1);
    form_changed(P.form);
}

static int edited(void *data)
{
    (void) data;
    const NewsFeed *f = &P.f[W.feed];
    int own = *f->colour == '#';
    return strcmp(sx_entry_get(W.name), f->name) || strcmp(sx_entry_get(W.url), f->url) || memcmp(W.in, W.was, sizeof W.in) ||
           sx_check_get(W.automatic) == own || (own && strcasecmp(sx_color_field_get(W.colour), f->colour));
}

static void on_leave(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

static void edit(int feed)
{
    if (W.d) {
        sys_dialog_raise(W.d);
        return;
    }
    int high;
    SxApp *a = sys_app();
    const Pills like = { .in = W.in };
    pill_box(&like, a, sx_pt(a, 560) - 2 * sx_space(a, SX_EDGE), 0, NULL, &high);
    W.feed = feed;
    W.d = sys_dialog_new(N_("Edit"), NULL, 560, 205 + high * 100.0 / sx_pt(a, 100), gone, NULL);
    if (!W.d)
        return;
    const NewsFeed *f = &P.f[feed];
    SysForm *fo = sys_dialog_form(W.d);
    SxWindow *win = form_window(fo);
    int own = *f->colour == '#', nc;
    SxWidget **cw, *line[4];
    snprintf(W.number, sizeof W.number, "%d", own ? feed : atoi(f->colour));
    form_full_width(fo);
    W.name = sx_entry_new(win, f->name, "");
    form_row(fo, N_("Name"), W.name);
    W.url = sx_entry_new(win, f->url, "https://");
    sx_entry_chars(W.url, 60);
    form_row(fo, N_("Link"), W.url);
    W.automatic = sx_check_new(win, _("Automatic"), !own);
    sx_widget_on_change(W.automatic, on_automatic, NULL);
    W.colour = sx_color_field_new(win, on_colour, NULL);
    nc = sx_color_field_widgets(W.colour, &cw);
    line[0] = W.automatic;
    for (int i = 0; i < nc && i < 3; i++)
        line[1 + i] = cw[i];
    form_line(fo, N_("Colour"), line, 1 + (nc < 3 ? nc : 3));
    if (own)
        sx_color_field_set(W.colour, f->colour);
    else
        colour_shown();
    for (int c = 0; c < P.n_all; c++)
        W.in[c] = W.was[c] = (signed char) in_cat(f, P.cat[c]);
    SxWidget *pills = pills_new(win, W.in, 0);
    if (pills)
        form_wide(fo, pills);
    sys_dialog_button(W.d, N_("Delete"), SX_BUTTON_DANGER, on_delete);
    sys_dialog_button(W.d, N_("Cancel"), SX_BUTTON_NORMAL, on_leave);
    sys_dialog_button(W.d, N_("Save"), SX_BUTTON_ACCENT, on_save);
    sys_dialog_ready(W.d);
    sys_dialog_asks(W.d, edited);
}

/* ---- the rows and the buttons ---- */
static void on_action(SxWidget *w, int row, int action, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.rows || W.d)
        return;
    int i = P.row[row];
    if (action == 1) {
        edit(i);
        return;
    }
    P.f[i].on = !P.f[i].on;
    show(i);
    form_changed(P.form);
}

static void on_open(SxWidget *w, int row, void *data)
{
    (void) w; (void) data;
    if (row >= 0 && row < P.rows)
        edit(P.row[row]);
}

/* a new link: into the list, with the categories clicked. One that is there already isn't put in twice */
static void on_add(SxWidget *w, void *data)
{
    (void) w; (void) data;
    NewsFeed f = { .on = 1 };
    char u[1100];
    int most = -1;
    if (W.d) {
        sys_dialog_raise(W.d);
        return;
    }
    snprintf(u, sizeof u, "%s", sx_entry_get(P.link));
    const char *url = sx_trim(u);
    if (!address_ok(url) || strlen(url) >= sizeof f.url) {
        sys_status(_("The address begins with https:// or http://"));
        return;
    }
    for (int i = 0; i < P.n; i++) {
        if (!P.f[i].gone && !strcmp(P.f[i].url, url)) {
            sys_status(_("This link is in the list already."));
            return;
        }
        if (*P.f[i].colour != '#' && atoi(P.f[i].colour) > most)
            most = atoi(P.f[i].colour);
    }
    char cats[200];
    marked(P.in, cats, sizeof cats);
    news_feed_cats(&f, cats);           /* none clicked: General */
    const char *host = strstr(url, "://") + 3;
    snprintf(f.url, sizeof f.url, "%.999s", url);
    snprintf(f.name, sizeof f.name, "%.*s", (int) strcspn(host, "/:?#"), host);     /* until the first fetch */
    snprintf(f.colour, sizeof f.colour, "%d", most + 1);
    NewsFeed *more = realloc(P.f, (size_t) (P.n + 1) * sizeof *more);
    if (!more)
        return;
    P.f = more;
    P.f[P.n++] = f;
    sx_entry_set(P.link, "");
    memset(P.in, 0, sizeof P.in);
    categories(0);
    for (int c = 0; c < P.n_cats && !in_cat(&f, P.cat[P.tab]); c++)      /* shown where it went */
        if (in_cat(&f, P.cat[c]))
            P.tab = c;
    show(P.n - 1);
    form_changed(P.form);
}

static void fetched(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) out; (void) data;
    P.fetching = 0;
    if (!sys_form_is(P.form, P.token))
        return;
    if (!form_dirty(P.form) && !W.d) {      /* a new link knows its name now */
        free(P.f);
        P.n = news_feeds_load(&P.f, &P.bad);
        categories(1);
    }
    show(-1);
    show_last();
}

static void on_fetch(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (form_dirty(P.form)) {
        sys_status(_("Apply the changes first."));
        return;
    }
    char *argv[] = { news(), "--fetch", NULL };
    if (!P.fetching && sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_QUIET, fetched, NULL) >= 0)
        P.fetching = 1;
    show_last();
}

static void on_window(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { news(), NULL };
    sys_spawn(argv);
}

static int stamp(struct timespec *t)
{
    char path[1200];
    struct stat st;
    news_feeds_path(path, sizeof path);
    if (stat(path, &st) != 0)
        return 0;
    *t = st.st_mtim;
    return 1;
}

/* the list in slynxedit; saved there, it's read here when this window has the keyboard again */
static void on_text(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char path[1200];
    struct timespec t;
    if (form_dirty(P.form)) {
        sys_status(_("Apply the changes first."));
        return;
    }
    if (!stamp(&t) && news_feeds_save(P.f, P.n) != 0) {     /* still slynx's own list: a file of yours first */
        sys_status(_("Couldn't write a settings file."));
        return;
    }
    stamp(&P.stamp);
    news_feeds_path(path, sizeof path);
    char *argv[] = { "slynxedit", path, NULL };
    sys_spawn(argv);
}

/* ---- the page ---- */
static void say_bad(void)
{
    char t[200];
    if (!P.bad)
        return;
    snprintf(t, sizeof t, _("Line %d of the list can't be read."), P.bad);
    sys_status(t);
}

static void load(SysForm *f)
{
    if (W.d)                            /* Revert: its link may not be there any more */
        sys_dialog_close(W.d);
    form_theme_load(f);
    free(P.f);
    P.n = news_feeds_load(&P.f, &P.bad);
    stamp(&P.stamp);
    memset(P.in, 0, sizeof P.in);       /* Revert: what was clicked for a new link goes too */
    P.n_all = 0;
    categories(1);
    show(-1);
    show_last();
    say_bad();
}

static int apply(SysForm *f, char *msg, int len)
{
    char off[1000] = "";
    if (W.d) {                          /* it counts the links as they are */
        sys_dialog_raise(W.d);
        sys_dialog_status(W.d, _("Save or cancel this one first."));
        *msg = 0;
        return 0;
    }
    for (int c = 0; c < P.n_cats; c++)
        if (P.off[c]) {
            size_t l = strlen(off);
            snprintf(off + l, sizeof off - l, "%s%s", l ? ", " : "", P.cat[c]);
        }
    if (*off)
        sx_setting_put("news", "off", off);
    else
        sx_setting_remove("news", "off");
    if (!form_theme_apply(f, msg, len))
        return 0;
    if (news_feeds_save(P.f, P.n) != 0) {
        if (P.bad)
            snprintf(msg, (size_t) len, _("Line %d of the list can't be read."), P.bad);
        else
            snprintf(msg, (size_t) len, "%s", _("Couldn't write a settings file."));
        return 0;
    }
    int n = 0;
    for (int i = 0; i < P.n; i++) {
        if (P.f[i].gone)
            continue;
        P.f[n] = P.f[i];
        snprintf(P.f[n].was, sizeof P.f[n].was, "%s", P.f[n].url);
        snprintf(P.f[n].had, sizeof P.f[n].had, "%s", P.f[n].cats);
        n++;
    }
    P.n = n;
    show(-1);
    char *argv[] = { news(), "--cron-sync", NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't write the crontab"));
        return 0;
    }
    stamp(&P.stamp);
    snprintf(msg, (size_t) len, "%s", _("Saved."));
    return 1;
}

static void page_gone(SysForm *f, void *data)
{
    (void) f; (void) data;
    if (W.d)
        sys_dialog_close(W.d);
}

static void focus(SysForm *f)
{
    struct timespec t;
    if (!sys_form_is(f, P.token) || P.fetching)
        return;
    show_last();
    if (!form_dirty(f) && !W.d && stamp(&t) && (t.tv_sec != P.stamp.tv_sec || t.tv_nsec != P.stamp.tv_nsec))
        sys_again();                    /* changed in slynxedit: perhaps other categories too */
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    static const char *const V[] = { "1", "3", "6", "12", "24" },
        *const V_NAMES[] = { N_("1 hour"), N_("3 hours"), N_("6 hours"), N_("12 hours"), N_("24 hours") };
    static const char *const K[] = { "10", "50", "100", "200", "500", "1000" };
    const char *head[] = { "", "", _("Name"), _("Votes"), _("Link") };
    P.form = f, P.token = form_token(f);
    form_on_free(f, page_gone, NULL);
    form_setting_toggle(f, N_("Fetch news"), "news", "collect", 0);
    form_tip(f, N_("Fetches the links below with cron. Off: nothing is fetched."));
    form_setting_dropdown(f, N_("Every"), "news", "hours", V, V_NAMES, 5, "3");
    form_setting_dropdown(f, N_("Articles per category"), "news", "keep", K, K, 6, NEWS_KEEP);
    form_tip(f, N_("The newest are kept. Older ones go with the next fetch."));
    P.fetch = sx_button_new(win, _("Fetch now"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.fetch, on_fetch, NULL);
    P.last = sx_label_new(win, "", SX_LABEL_DIM);
    SxWidget *line[] = { P.fetch, P.last };
    form_line_left(f, line, 2);
    form_gap(f);
    free(P.f);
    P.n = news_feeds_load(&P.f, &P.bad);
    P.n_all = 0;
    categories(1);
    P.pills = pills_new(win, NULL, 0);
    if (P.pills)
        form_wide(f, P.pills);
    P.cat_on = sx_toggle_new(win, _("On"), 1);
    sx_widget_on_change(P.cat_on, on_cat, NULL);
    P.cat_del = sx_button_new(win, _("Delete"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.cat_del, on_cat_delete, NULL);
    SxWidget *cat[] = { P.cat_on, P.cat_del };
    form_line_left(f, cat, 2);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_list_headers(P.list, head, 5);     /* the first: room for the warning sign */
    sx_list_keep_place(P.list, 1);
    sx_list_on_action(P.list, on_action, NULL);
    sx_list_on_activate(P.list, on_open, NULL);
    form_fill(f, P.list, 120, 195);
    form_heading(f, N_("Add a link"));
    P.link = sx_entry_new(win, "", "https://");
    sx_entry_chars(P.link, 60);
    sx_entry_room(P.link, 1100);
    SxWidget *add[] = { P.link, sx_button_new(win, _("Add"), SX_BUTTON_NORMAL) };
    sx_widget_on_change(P.link, on_add, NULL);  /* Enter */
    sx_widget_on_change(add[1], on_add, NULL);
    form_line_left(f, add, 2);
    P.belongs = pills_new(win, P.in, 1);
    if (P.belongs)
        form_wide(f, P.belongs);
    form_gap(f);
    SxWidget *b[] = { sx_button_new(win, _("Edit the list"), SX_BUTTON_NORMAL), sx_button_new(win, _("Open slynxnews"), SX_BUTTON_ACCENT) };
    sx_widget_on_change(b[0], on_text, NULL);
    sx_widget_tip(b[0], _("All links, in slynxedit"));
    sx_widget_on_change(b[1], on_window, NULL);
    form_line_left(f, b, 2);
}

const SysPage page_news = {
    .area = N_("Programs"), .name = "slynxnews", .id = "programs/slynxnews",
    .words = "slynxnews news rss atom feeds media papers collect cron categories",
    .about = N_("News from RSS and Atom feeds, collected on this computer."),
    .build = build, .load = load, .apply = apply, .focus = focus,
};
