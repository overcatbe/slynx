/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Documentation → Handbook, All keys: slynx's user documentation, one plain text file a page, in handbook/ in the
 * source, share/slynx/handbook installed (SLYNX_DOCDIR, for trying the texts from the source, wins). The same files
 * make the wiki and the one file for a persona (tools/handbook). The format:
 *
 *   name: millerSX             the head, up to the first empty line: the page's name, what it is,
 *   what: the file manager     and its settings in slynxsys
 *   settings: page:desktop/programs/millersx
 *
 *   == Heading                 a section
 *   a paragraph                lines up to an empty one, wrapped to the window
 *   - item                     a bullet; a line indented by two spaces goes on with it
 *   cmd: slynx | what it does  a row of a table, of one kind as long as they follow each other:
 *   key: F2 | rename           cmd, key, file have two columns,
 *   set: Name | values | dflt  set has three (- : no default)
 *       four spaces            as it stands, line by line (a licence)
 *   [words > doc:millersx]     a link: doc: another page, page: a page of slynxsys, https://… the browser
 *
 * A new page needs only its file: one that isn't in GROUPS below is a program, with its icon. In English only. */
#define _GNU_SOURCE
#include "../sys.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGES_MAX 96
#define SECTIONS_MAX 48
#define LINKS_MAX 24
#define HITS_MAX 120

/* ---- the files ---- */
typedef struct {
    char id[40], name[80], what[200], settings[160];
} HbPage;

static HbPage BOOK[PAGES_MAX];
static int N_BOOK;

static const char *book_dir(void)
{
    const char *d = getenv("SLYNX_DOCDIR");
    return d && *d ? d : SLYNX_DATADIR "/handbook";
}

static FILE *page_open(const char *id)
{
    char path[1200];
    return sx_fits(path, "%s/%s.txt", book_dir(), id) ? fopen(path, "re") : NULL;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const HbPage *) a)->name, ((const HbPage *) b)->name);
}

static void book_read(void)
{
    N_BOOK = 0;
    DIR *d = opendir(book_dir());
    for (struct dirent *e; d && N_BOOK < PAGES_MAX && (e = readdir(d));) {
        size_t l = strlen(e->d_name);
        HbPage *p = &BOOK[N_BOOK];
        if (e->d_name[0] == '.' || l < 5 || l - 4 >= sizeof p->id || strcmp(e->d_name + l - 4, ".txt"))
            continue;
        memset(p, 0, sizeof *p);
        memcpy(p->id, e->d_name, l - 4);
        FILE *f = page_open(p->id);
        char line[400];
        while (f && fgets(line, sizeof line, f) && *sx_trim(line)) {
            if (!strncmp(line, "name: ", 6))
                snprintf(p->name, sizeof p->name, "%.79s", line + 6);
            else if (!strncmp(line, "what: ", 6))
                snprintf(p->what, sizeof p->what, "%.199s", line + 6);
            else if (!strncmp(line, "settings: page:", 15))
                snprintf(p->settings, sizeof p->settings, "%.159s", line + 15);
        }
        if (f)
            fclose(f);
        N_BOOK += *p->name != 0;
    }
    if (d)
        closedir(d);
    qsort(BOOK, (size_t) N_BOOK, sizeof *BOOK, by_name);
}

static const HbPage *page_of(const char *id)
{
    for (int i = 0; i < N_BOOK; i++)
        if (!strcmp(BOOK[i].id, id))
            return &BOOK[i];
    return NULL;
}

int sys_handbook_has(const char *id)        /* main.c: slynxsys --page doc/millersx */
{
    FILE *f = *id && !strchr(id, '/') && strlen(id) < sizeof BOOK[0].id ? page_open(id) : NULL;
    if (f)
        fclose(f);
    return f != NULL;
}

/* ---- words with links in them ---- */
typedef struct {
    int start, len;
    char to[200];                       /* doc:…, page:…, https://… */
} Link;

typedef struct {
    int x, y, w, h, link;
} Hit;

typedef struct {
    char *text;                         /* as shown: the links' words in their place */
    Link link[LINKS_MAX];
    int n_links;
    Hit hit[HITS_MAX];                  /* where their pieces were drawn */
    int n_hits, hot;
    int face;                           /* FACE_* */
} Words;

enum { FACE_TEXT, FACE_BOLD, FACE_MONO, FACE_DIM };

static XftFont *face_font(SxApp *a, int face)
{
    static XftFont *mono;
    static char spec[200];
    static double scale;
    if (face == FACE_BOLD)
        return a->font_bold ? a->font_bold : a->font;
    if (face != FACE_MONO)
        return a->font;
    const char *want = sx_theme_get("font-mono");
    want = want && *want ? want : "monospace:size=11";
    if (!mono || strcmp(spec, want) || scale != a->scale) {     /* (the theme's, as it is now) */
        mono = sx_font_open(a, want);
        snprintf(spec, sizeof spec, "%s", want);
        scale = a->scale;
    }
    return mono ? mono : a->font;
}

/* "see [the page > page:system/sound]" → "see the page", one link */
static void words_set(Words *t, const char *in, int face)
{
    t->text = malloc(strlen(in) + 1);
    t->face = face;
    t->hot = -1;
    size_t o = 0;
    for (const char *p = in; t->text && *p;) {
        const char *end = *p == '[' ? strchr(p, ']') : NULL, *arrow = end ? strstr(p, " > ") : NULL;
        if (arrow && arrow < end && t->n_links < LINKS_MAX &&
            (!strncmp(arrow + 3, "doc:", 4) || !strncmp(arrow + 3, "page:", 5) || !strncmp(arrow + 3, "https://", 8))) {
            Link *l = &t->link[t->n_links++];
            l->start = (int) o;
            l->len = (int) (arrow - p - 1);
            memcpy(t->text + o, p + 1, (size_t) l->len);
            o += (size_t) l->len;
            snprintf(l->to, sizeof l->to, "%.*s", (int) (end - arrow - 3), arrow + 3);
            p = end + 1;
        } else {
            t->text[o++] = *p++;
        }
    }
    if (t->text)
        t->text[o] = 0;
}

static int link_of(const Words *t, int i)   /* the link byte i is in, -1 none */
{
    for (int k = 0; k < t->n_links; k++)
        if (i >= t->link[k].start && i < t->link[k].start + t->link[k].len)
            return k;
    return -1;
}

static int words_width(SxApp *a, const Words *t)    /* its longest line, not wrapped */
{
    XftFont *f = face_font(a, t->face);
    int most = 0;
    for (const char *s = t->text; s && *s;) {
        int n = (int) strcspn(s, "\n"), w = sx_text_width_n(a, f, s, n);
        most = w > most ? w : most;
        s += n + (s[n] == '\n');
    }
    return most;
}

static const char *word_cut(SxApp *a, XftFont *f, const char *s, const char *we, int room)
{
    const char *cut = NULL, *slash = NULL;
    for (const char *p = s + 1; p < we; p++) {
        if (((unsigned char) *p & 0xc0) == 0x80)
            continue;                   /* inside a character */
        if (sx_text_width_n(a, f, s, (int) (p - s)) > room)
            break;
        cut = p;
        if (p[-1] == '/' && p - s > 2)
            slash = p;
    }
    return slash ? slash : cut ? cut : we;
}

/* its lines at this width, how many; with c: drawn at x, y, the links' pieces remembered */
static int words_lines(SxApp *a, Words *t, int x0, int y0, int width, SxCanvas *c)
{
    XftFont *f = face_font(a, t->face);
    int lh = sx_font_height(f), n = 0, hang = 0, bullet_w = sx_text_width(a, f, "•  ");
    if (c)
        t->n_hits = 0;
    for (const char *s = t->text; s && *s;) {
        int first = s == t->text || s[-1] == '\n';
        if (first)                      /* a bullet: what wraps goes on under its text */
            hang = !strncmp(s, "•  ", strlen("•  ")) ? bullet_w : 0;
        int indent = first ? 0 : hang;
        const char *end = s, *fit = NULL;
        while (*end && *end != '\n') {
            const char *we = end;
            while (*we == ' ')
                we++;
            while (*we && *we != ' ' && *we != '\n')
                we++;
            if (sx_text_width_n(a, f, s, (int) (we - s)) > width - indent) {
                if (!fit)               /* a word longer than the line (a path): cut, after a / where it can be */
                    end = word_cut(a, f, s, we, width - indent);
                break;
            }
            fit = end = we;
        }
        if (c) {                        /* the line in pieces: plain, or one link's */
            int x = x0 + indent, y = y0 + n * lh;
            for (const char *q = s; q < end;) {
                int k = link_of(t, (int) (q - t->text));
                const char *r = q;
                while (r < end && link_of(t, (int) (r - t->text)) == k)
                    r++;
                int pw = sx_text_width_n(a, f, q, (int) (r - q));
                const XftColor *col = k >= 0 ? &a->theme.accent : t->face == FACE_DIM ? &a->theme.dim : &a->theme.fg;
                sx_text_n(c, f, col, x, y, q, (int) (r - q));
                if (k >= 0) {
                    sx_fill(c, col, x, y + lh - sx_pt(a, 1.5), pw, k == t->hot ? sx_pt(a, 1.5) : 1);
                    if (t->n_hits < HITS_MAX)
                        t->hit[t->n_hits++] = (Hit) { x, y, pw, lh, k };
                }
                x += pw;
                q = r;
            }
        }
        n++;
        s = end;
        while (*s == ' ')
            s++;
        if (*s == '\n')
            s++;
    }
    return n ? n : 1;
}

static int words_at(const Words *t, int x, int y)   /* the link there (in the window), -1 none */
{
    for (int i = 0; i < t->n_hits; i++)
        if (x >= t->hit[i].x && x < t->hit[i].x + t->hit[i].w && y >= t->hit[i].y && y < t->hit[i].y + t->hit[i].h)
            return t->hit[i].link;
    return -1;
}

static void go(const char *to)
{
    char id[260];
    if (!strncmp(to, "doc:", 4)) {
        snprintf(id, sizeof id, "doc/handbook/%s", to + 4);
        sys_go(id);
    } else if (!strncmp(to, "page:", 5)) {
        sys_go(to + 5);
    } else {
        char *argv[] = { "xdg-open", (char *) to, NULL };
        sx_spawn(argv, NULL);
    }
}

static void hand(SxWidget *w, int on)
{
    static Cursor c;
    Display *d = w->win->app->dpy;
    if (!c)
        c = XCreateFontCursor(d, 60);       /* XC_hand2: a link */
    if (on)
        XDefineCursor(d, w->win->win, c);
    else
        XUndefineCursor(d, w->win->win);
}

/* ---- a paragraph ---- */
typedef struct {
    SxWidget base;
    Words t;
} Para;

static void para_paint(SxWidget *w, SxCanvas *c)
{
    words_lines(w->win->app, &((Para *) w)->t, w->x, w->y, w->w, c);
}

static int para_height(SxWidget *w, int width)
{
    Words *t = &((Para *) w)->t;
    return words_lines(w->win->app, t, 0, 0, width, NULL) * sx_font_height(face_font(w->win->app, t->face));
}

static void para_size(SxWidget *w, int *width, int *height)
{
    *width = words_width(w->win->app, &((Para *) w)->t);
    *height = sx_font_height(face_font(w->win->app, ((Para *) w)->t.face));
}

static void para_motion(SxWidget *w, int x, int y)
{
    Words *t = &((Para *) w)->t;
    int k = words_at(t, x + w->x, y + w->y);
    if (k != t->hot) {
        t->hot = k;
        hand(w, k >= 0);
        sx_widget_redraw(w);
    }
}

static void para_press(SxWidget *w, int x, int y, int button)
{
    Words *t = &((Para *) w)->t;
    int k = button == Button1 ? words_at(t, x + w->x, y + w->y) : -1;
    if (k >= 0) {
        hand(w, 0);
        go(t->link[k].to);
    }
}

static void para_destroy(SxWidget *w)
{
    free(((Para *) w)->t.text);
}

static const SxClass PARA = { .name = "handbook text", .paint = para_paint, .size = para_size, .motion = para_motion,
                              .press = para_press, .destroy = para_destroy, .height_for = para_height };

static SxWidget *para_new(SxWindow *win, const char *text, int face)
{
    Para *p = calloc(1, sizeof *p);
    p->base.cls = &PARA;
    p->base.visible = 1;
    words_set(&p->t, text, face);
    sx_window_add(win, &p->base);
    return &p->base;
}

/* ---- a table: every cell wraps, nothing is cut ---- */
typedef struct {
    SxWidget base;
    int cols, rows, cap, head;          /* head: its first row says what the columns are */
    Words *cell;                        /* rows * cols */
    int hot;                            /* the cell whose link is under the mouse, -1 none */
} Table;

static void table_columns(Table *t, int width, int x[3], int w[3])
{
    SxApp *a = t->base.win->app;
    int gap = sx_pt(a, 13.5), nat[3] = { 0 };
    for (int i = 0; i < t->rows * t->cols; i++) {
        int n = words_width(a, &t->cell[i]);
        nat[i % t->cols] = n > nat[i % t->cols] ? n : nat[i % t->cols];
    }
    w[0] = nat[0] < width * 36 / 100 ? nat[0] : width * 36 / 100;
    w[2] = t->cols < 3 ? 0 : nat[2] < width * 28 / 100 ? nat[2] : width * 28 / 100;
    w[1] = width - w[0] - gap - (t->cols > 2 ? w[2] + gap : 0);
    x[0] = 0, x[1] = w[0] + gap, x[2] = x[1] + w[1] + gap;
}

/* its height at this width; with c: drawn */
static int table_rows(Table *t, int width, SxCanvas *c)
{
    SxWidget *wd = &t->base;
    SxApp *a = wd->win->app;
    int x[3], w[3], pad = sx_pt(a, 3), y = 0;
    table_columns(t, width, x, w);
    for (int r = 0; r < t->rows; r++) {
        int tall = 0;
        for (int k = 0; k < t->cols; k++) {
            Words *s = &t->cell[r * t->cols + k];
            int h = words_lines(a, s, 0, 0, w[k], NULL) * sx_font_height(face_font(a, s->face));
            tall = h > tall ? h : tall;
        }
        if (c) {
            for (int k = 0; k < t->cols; k++)
                words_lines(a, &t->cell[r * t->cols + k], wd->x + x[k], wd->y + y + pad, w[k], c);
            if (r < t->rows - 1)
                sx_fill(c, &a->theme.border, wd->x, wd->y + y + tall + 2 * pad - 1, width, 1);
        }
        y += tall + 2 * pad;
    }
    return y;
}

static void table_paint(SxWidget *w, SxCanvas *c)
{
    table_rows((Table *) w, w->w, c);
}

static int table_height(SxWidget *w, int width)
{
    return table_rows((Table *) w, width, NULL);
}

static void table_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 300);
    *height = table_rows((Table *) w, w->w > 0 ? w->w : 100000, NULL);
}

static void table_motion(SxWidget *w, int x, int y)
{
    Table *t = (Table *) w;
    int now = -1;
    for (int i = 0; i < t->rows * t->cols; i++) {
        Words *s = &t->cell[i];
        int k = words_at(s, x + w->x, y + w->y);
        if (k != s->hot) {
            s->hot = k;
            sx_widget_redraw(w);
        }
        if (k >= 0)
            now = i;
    }
    if (now != t->hot) {
        t->hot = now;
        hand(w, now >= 0);
    }
}

static void table_press(SxWidget *w, int x, int y, int button)
{
    Table *t = (Table *) w;
    for (int i = 0; button == Button1 && i < t->rows * t->cols; i++) {
        int k = words_at(&t->cell[i], x + w->x, y + w->y);
        if (k >= 0) {
            hand(w, 0);
            go(t->cell[i].link[k].to);
            return;
        }
    }
}

static void table_destroy(SxWidget *w)
{
    Table *t = (Table *) w;
    for (int i = 0; i < t->rows * t->cols; i++)
        free(t->cell[i].text);
    free(t->cell);
}

static const SxClass TABLE = { .name = "handbook table", .paint = table_paint, .size = table_size, .motion = table_motion,
                               .press = table_press, .destroy = table_destroy, .height_for = table_height };

static Table *table_new(SxWindow *win, int cols)
{
    Table *t = calloc(1, sizeof *t);
    t->base.cls = &TABLE;
    t->base.visible = 1;
    t->cols = cols;
    t->hot = -1;
    sx_window_add(win, &t->base);
    return t;
}

/* row: "a | b" or "a | b | c"; face: the first column's */
static void table_add(Table *t, const char *row, int face)
{
    if (t->rows == t->cap) {
        int cap = t->cap ? t->cap * 2 : 16;
        Words *m = realloc(t->cell, sizeof *m * (size_t) (cap * t->cols));
        if (!m)
            return;
        t->cell = m, t->cap = cap;
    }
    char *all = strdup(row), *p = all;
    if (!all)
        return;
    for (int k = 0; k < t->cols; k++) {
        char *bar = p && k < t->cols - 1 ? strstr(p, " | ") : NULL;
        if (bar)
            *bar = 0;
        Words *w = &t->cell[t->rows * t->cols + k];
        memset(w, 0, sizeof *w);
        words_set(w, p ? (k == 2 && !strcmp(sx_trim(p), "-") ? "" : sx_trim(p)) : "", k ? (face == FACE_DIM ? FACE_DIM : FACE_TEXT) : face);
        p = bar ? bar + 3 : NULL;
    }
    free(all);
    t->rows++;
}

/* ---- the row of a page's sections (or All keys' pages): chips, a click goes to it ---- */
typedef struct {
    SxWidget base;
    char name[SECTIONS_MAX][80];
    SxWidget *target[SECTIONS_MAX];
    int n, hot;
} Chips;

static int chips_layout(SxWidget *w, int width, int *bx, int *by, int *bw)
{
    Chips *r = (Chips *) w;
    SxApp *a = w->win->app;
    int gap = sx_pt(a, 4.5), h = sx_font_height(a->font) + sx_pt(a, 7.5), x = 0, y = 0;
    for (int i = 0; i < r->n; i++) {
        int cw = sx_text_width(a, a->font, r->name[i]) + 2 * sx_pt(a, 7.5);
        if (x > 0 && x + cw > width)
            x = 0, y += h + gap;
        if (bx)
            bx[i] = x, by[i] = y, bw[i] = cw;
        x += cw + gap;
    }
    return r->n ? y + h : 0;
}

static void chips_paint(SxWidget *w, SxCanvas *c)
{
    Chips *r = (Chips *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int bx[SECTIONS_MAX], by[SECTIONS_MAX], bw[SECTIONS_MAX], h = sx_font_height(a->font) + sx_pt(a, 7.5);
    chips_layout(w, w->w, bx, by, bw);
    for (int i = 0; i < r->n; i++) {
        int on = i == r->hot && w->hover;
        XftColor back;
        sx_color_mix(a, &t->bg, &t->fg, on ? 2 * t->hover : t->hover, &back);
        sx_rrect(c, &back, w->x + bx[i], w->y + by[i], bw[i], h, sx_line_px(a, t->radius));
        sx_text(c, a->font, on ? &t->accent : &t->fg, w->x + bx[i] + sx_pt(a, 7.5), w->y + by[i] + sx_pt(a, 3.75), r->name[i]);
    }
}

static int chips_height(SxWidget *w, int width)
{
    return chips_layout(w, width, NULL, NULL, NULL);
}

static void chips_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 225);
    *height = chips_layout(w, w->w > 0 ? w->w : 100000, NULL, NULL, NULL);
}

static int chip_at(SxWidget *w, int x, int y)
{
    Chips *r = (Chips *) w;
    int bx[SECTIONS_MAX], by[SECTIONS_MAX], bw[SECTIONS_MAX], h = sx_font_height(w->win->app->font) + sx_pt(w->win->app, 7.5);
    chips_layout(w, w->w, bx, by, bw);
    for (int i = 0; i < r->n; i++)
        if (x >= bx[i] && x < bx[i] + bw[i] && y >= by[i] && y < by[i] + h)
            return i;
    return -1;
}

static void chips_motion(SxWidget *w, int x, int y)
{
    int i = chip_at(w, x, y);
    if (i != ((Chips *) w)->hot) {
        ((Chips *) w)->hot = i;
        sx_widget_redraw(w);
    }
}

static void scroll_to(SxWidget *to)
{
    if (!to || !to->scroll)
        return;
    sx_scroll_to(to->scroll, to->cy - 2 * sx_space(to->win->app, SX_TO_LABEL));
    sx_window_redraw(to->win);
}

static void chips_press(SxWidget *w, int x, int y, int button)
{
    int i = button == Button1 ? chip_at(w, x, y) : -1;
    if (i >= 0)
        scroll_to(((Chips *) w)->target[i]);
}

static const SxClass CHIPS = { .name = "handbook sections", .paint = chips_paint, .size = chips_size, .motion = chips_motion,
                               .press = chips_press, .height_for = chips_height };

static Chips *chips_new(SxWindow *win)
{
    Chips *r = calloc(1, sizeof *r);
    r->base.cls = &CHIPS;
    r->base.visible = 1;
    r->hot = -1;
    sx_window_add(win, &r->base);
    return r;
}

static int chips_add(Chips *r, const char *name)
{
    if (r->n == SECTIONS_MAX)
        return -1;
    snprintf(r->name[r->n], sizeof r->name[0], "%s", name);
    return r->n++;
}

/* ---- the programs: an icon each, its name under it; the mouse on one says what it is ---- */
typedef struct {
    SxWidget base;
    const HbPage *p[PAGES_MAX];
    SxImage *im[PAGES_MAX];
    int n, hot;
} Programs;

#define PROGRAMS_ROW 6                  /* side by side, at most */
#define PROGRAMS_ICON 42
static int programs_cell(SxApp *a, int width, int *cw, int *ch)     /* how many side by side */
{
    int k = width / sx_pt(a, 105);
    k = k < 1 ? 1 : k > PROGRAMS_ROW ? PROGRAMS_ROW : k;
    *cw = width / k;
    *ch = sx_pt(a, PROGRAMS_ICON) + sx_font_height(a->font) + 3 * sx_pt(a, 10.5);
    return k;
}

static void programs_paint(SxWidget *w, SxCanvas *c)
{
    Programs *g = (Programs *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftFont *font = a->font;
    int cw, ch, k = programs_cell(a, w->w, &cw, &ch), px = sx_pt(a, PROGRAMS_ICON), pad = sx_pt(a, 10.5);
    for (int i = 0; i < g->n; i++) {
        int x = w->x + i % k * cw, y = w->y + i / k * ch;
        const char *name = g->p[i]->name;
        if (i == g->hot && w->hover)
            sx_rrect(c, &t->surface, x, y, cw, ch, sx_line_px(a, t->radius));
        if (!g->im[i])
            g->im[i] = sx_icon_load_ours(a, name, px);
        if (!g->im[i]) {                /* no icon of its own: its letter */
            char letter[2];
            const char *own = !strncmp(name, "slynx", 5) ? name + 5 + (name[5] == '-') : name;
            g->im[i] = sx_icon_letter(a, own, px, letter);
        }
        sx_image_draw(c, g->im[i], x + (cw - px) / 2, y + pad, px, px);
        int split = sx_brand_split(name), tw = sx_text_width(a, font, name), tx = x + (cw - tw) / 2, ty = y + 2 * pad + px;
        split = split > 0 ? split : (int) strlen(name);
        sx_text_n(c, font, &t->fg, tx, ty, name, split);
        sx_text(c, font, &t->accent, tx + sx_text_width_n(a, font, name, split), ty, name + split);
    }
}

static int programs_height(SxWidget *w, int width)
{
    int cw, ch, k = programs_cell(w->win->app, width, &cw, &ch);
    return (((Programs *) w)->n + k - 1) / k * ch;
}

static void programs_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 300);
    *height = programs_height(w, w->w > 0 ? w->w : *width);
}

static int program_at(SxWidget *w, int x, int y, int box[4])
{
    int cw, ch, k = programs_cell(w->win->app, w->w, &cw, &ch), i = y / ch * k + x / cw;
    if (x < 0 || y < 0 || x / cw >= k || i >= ((Programs *) w)->n)
        return -1;
    box[0] = w->x + x / cw * cw, box[1] = w->y + y / ch * ch, box[2] = cw, box[3] = ch;
    return i;
}

static void programs_motion(SxWidget *w, int x, int y)
{
    Programs *g = (Programs *) w;
    int box[4], i = program_at(w, x, y, box);
    if (i == g->hot)
        return;
    g->hot = i;
    if (i >= 0)
        sx_tip(w, box[0], box[1], box[2], box[3], g->p[i]->what);
    else
        sx_tip_forget(w);
    sx_widget_redraw(w);
}

static void programs_press(SxWidget *w, int x, int y, int button)
{
    int box[4], i = button == Button1 ? program_at(w, x, y, box) : -1;
    sx_tip_forget(w);
    if (i >= 0) {
        char to[60];
        snprintf(to, sizeof to, "doc:%s", ((Programs *) w)->p[i]->id);
        go(to);
    }
}

static void programs_destroy(SxWidget *w)
{
    for (int i = 0; i < ((Programs *) w)->n; i++)
        sx_image_free(((Programs *) w)->im[i]);
}

static const SxClass PROGRAMS = { .name = "handbook programs", .paint = programs_paint, .size = programs_size,
                                  .motion = programs_motion, .press = programs_press, .destroy = programs_destroy,
                                  .height_for = programs_height };

/* ---- how the pages are grouped ---- */
static const struct {
    const char *title, *ids[9];
} GROUPS[] = {
    { N_("First steps"), { "start", "ai", "files", "security", "faq", "credits", NULL } },
    { N_("Programs"), { NULL } },           /* every page that's in no other group */
    { N_("Settings"), { "slynxsys", "slynxsys-appearance", "slynxsys-system", "slynxsys-ai", "slynxsys-security",
                        "slynxsys-server", NULL } },
    { N_("Themes"), { "themes", "theme-file", "icons", "design", NULL } },
};
#define N_GROUPS ((int) (sizeof GROUPS / sizeof GROUPS[0]))

static int grouped(const char *id)
{
    for (int g = 0; g < N_GROUPS; g++)
        for (int i = 0; GROUPS[g].ids[i]; i++)
            if (!strcmp(GROUPS[g].ids[i], id))
                return 1;
    return 0;
}

/* ---- Documentation's column (main.c): every page, grouped as the first page has them ---- */
int sys_handbook_column(SxWidget *col, const char *page)
{
    if (!N_BOOK)
        book_read();
    if (sx_sidebar_get(col) < 0 && sx_sidebar_item_y(col, 0, NULL) < 0)     /* still empty */
        for (int g = 0; g < N_GROUPS; g++) {
            sx_sidebar_heading(col, _(GROUPS[g].title));
            for (int i = 0; !GROUPS[g].ids[0] && i < N_BOOK; i++)
                if (!grouped(BOOK[i].id))
                    sx_sidebar_item(col, BOOK[i].name, i);
            for (int i = 0; GROUPS[g].ids[i]; i++)
                if (page_of(GROUPS[g].ids[i]))
                    sx_sidebar_item(col, page_of(GROUPS[g].ids[i])->name, (int) (page_of(GROUPS[g].ids[i]) - BOOK));
        }
    const HbPage *p = *page ? page_of(page) : NULL;
    return p ? (int) (p - BOOK) : -1;
}

const char *sys_handbook_id(int k)
{
    return k >= 0 && k < N_BOOK ? BOOK[k].id : "";
}

/* ---- a page ---- */
static char WANT[80];                   /* the section to show when the page is built (a search's hit) */
static SxWidget *SHOW;

static void show_section(SysForm *f)
{
    (void) f;
    scroll_to(SHOW);
    SHOW = NULL;
}

static int kind_of(const char *l)       /* a table's row: how long its "key: " is, 0 none */
{
    return !strncmp(l, "cmd: ", 5) || !strncmp(l, "key: ", 5) || !strncmp(l, "set: ", 5) ? 5 : !strncmp(l, "file: ", 6) ? 6 : 0;
}

static int kind_face(const char *l)
{
    return *l == 'c' || *l == 'f' ? FACE_MONO : FACE_BOLD;
}

typedef struct {
    char *s;                            /* a paragraph or points being put together, any length */
    size_t n, cap;
} Text;

static void text_add(Text *t, const char *between, const char *l)
{
    size_t a = strlen(between), b = strlen(l);
    if (t->n + a + b + 1 > t->cap) {
        size_t cap = (t->n + a + b + 1) * 2;
        char *s = realloc(t->s, cap);
        if (!s)
            return;
        t->s = s, t->cap = cap;
    }
    memcpy(t->s + t->n, between, a);
    memcpy(t->s + t->n + a, l, b + 1);
    t->n += a + b;
}

static void flush(SysForm *f, Text *t, int face)
{
    if (t->n)
        form_wide(f, para_new(form_window(f), t->s, face));
    t->n = 0;
}

static void on_back(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("doc/handbook/");
}

static void on_settings(SxWidget *w, void *data)
{
    (void) w;
    sys_go(((const HbPage *) data)->settings);
}

static void build_page(SysForm *f, const HbPage *pg)
{
    SxWindow *win = form_window(f);
    FILE *fp = page_open(pg->id);
    if (!fp)
        return;
    SxWidget *top[2];
    int n_top = 0;
    top[n_top++] = sx_button_new(win, _("‹ Handbook"), SX_BUTTON_NORMAL);
    sx_widget_on_change(top[0], on_back, NULL);
    if (*pg->settings) {
        top[n_top] = sx_button_new(win, _("Settings"), SX_BUTTON_NORMAL);
        sx_widget_on_change(top[n_top++], on_settings, (void *) pg);
    }
    form_line_left(f, top, n_top);
    SxWidget *title[2] = { sys_name_new(win, pg->name), sx_label_new(win, pg->what, SX_LABEL_DIM) };
    char icon[60] = "";                 /* a program's, or the settings page's; the others have none */
    if (!grouped(pg->id) || !strcmp(pg->id, "slynxsys"))
        snprintf(icon, sizeof icon, "%.50s", pg->name);
    else if (!strncmp(pg->id, "slynxsys-", 9))
        snprintf(icon, sizeof icon, "%.50s", pg->id);
    if (*icon) {
        form_title(f, sys_icon_new(win, icon, 72), title, 2);
    } else {
        form_wide(f, title[0]);
        form_wide(f, title[1]);
    }
    char *raw = NULL;
    size_t cap = 0;
    Text buf = { 0 };
    Chips *chips = NULL;
    while (getline(&raw, &cap, fp) >= 0)      /* its sections first: the row over the text needs them */
        if (!strncmp(raw, "== ", 3)) {
            if (!chips)
                chips = chips_new(win);
            chips_add(chips, sx_trim(raw + 3));
        }
    if (chips && chips->n > 1)
        form_wide(f, &chips->base);
    rewind(fp);
    while (getline(&raw, &cap, fp) >= 0 && *sx_trim(raw))
        ;                                   /* the head */
    Table *t = NULL;
    char kind = 0;
    int bullet = 0, verbatim = 0, section = 0;
    while (getline(&raw, &cap, fp) >= 0) {
        int in = (int) strspn(raw, " ");
        char *l = sx_trim(raw);
        if (kind_of(l) && !in) {            /* rows of one kind after each other: one table */
            flush(f, &buf, FACE_TEXT);
            if (!t || *l != kind) {
                t = table_new(win, *l == 's' ? 3 : 2);
                kind = *l;
                if (*l == 's') {
                    char head[300];
                    snprintf(head, sizeof head, "%s | %s | %s", _("Setting"), _("What it can be"), _("Default"));
                    table_add(t, head, FACE_DIM);
                }
                form_wide(f, &t->base);
            }
            table_add(t, l + kind_of(l), kind_face(l));
            continue;
        }
        if (*l)
            t = NULL;
        if (!*l) {
            if (verbatim)                   /* an empty line inside a licence stays one */
                text_add(&buf, "\n", "");
            else
                flush(f, &buf, FACE_TEXT);
            bullet = 0;
        } else if (!strncmp(l, "== ", 3) && !in) {
            flush(f, &buf, verbatim ? FACE_DIM : FACE_TEXT);
            verbatim = 0;
            SxWidget *h = sx_label_new(win, l + 3, SX_LABEL_HEADING);
            form_gap(f);
            form_wide(f, h);
            if (chips && section < chips->n)
                chips->target[section++] = h;
            if (*WANT && !strcmp(WANT, l + 3))
                SHOW = h;
        } else if (in >= 4 && !bullet) {
            if (!verbatim)
                flush(f, &buf, FACE_TEXT);
            verbatim = 1;
            text_add(&buf, buf.n ? "\n" : "", l);
        } else if (l[0] == '-' && l[1] == ' ') {
            if (!bullet)
                flush(f, &buf, FACE_TEXT);
            bullet = 1;
            text_add(&buf, buf.n ? "\n•  " : "•  ", l + 2);
        } else {
            if (verbatim || (bullet && !in))
                flush(f, &buf, verbatim ? FACE_DIM : FACE_TEXT), verbatim = bullet = 0;
            text_add(&buf, buf.n ? " " : "", l);
        }
    }
    flush(f, &buf, verbatim ? FACE_DIM : FACE_TEXT);
    fclose(fp);
    free(raw);
    free(buf.s);
    *WANT = 0;
    if (SHOW)
        form_after(f, 50, show_section);    /* once it's laid out */
}

/* ---- the first page: search, and every page ---- */
enum { G_PAGES = 1, G_FOUND };
#define FOUND_MAX 200
static char QUERY[200];                 /* kept while slynxsys runs: back from a hit, the others are still there */
static struct {
    SysForm *form;
    SxWidget *entry, *list, *none;
    struct {
        char id[40], section[80];
    } hit[FOUND_MAX];
    int n;
} S;

/* every word of q in s (in any order, capitals alike) */
static int has_all(const char *s, const char *q)
{
    char words[200];
    snprintf(words, sizeof words, "%s", q);
    int any = 0;
    for (char *save = NULL, *w = strtok_r(words, " ", &save); w; w = strtok_r(NULL, " ", &save)) {
        if (!sx_fold_contains(s, w))
            return 0;
        any = 1;
    }
    return any;
}

/* a line as it's read: without its "key: ", the links' words only, " | " as · */
static void shown_line(const char *l, char *out, size_t n)
{
    Words t = { 0 };
    words_set(&t, l + kind_of(l) + (l[0] == '-' && l[1] == ' ' ? 2 : 0), FACE_TEXT);
    size_t o = 0;
    for (const char *p = t.text ? t.text : ""; *p && o + 4 < n;) {
        if (!strncmp(p, " | ", 3)) {
            o += (size_t) snprintf(out + o, n - o, " · ");
            p += 3;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    free(t.text);
}

static void found_add(const HbPage *p, const char *section, const char *text, char **rows)
{
    if (S.n == FOUND_MAX)
        return;
    snprintf(S.hit[S.n].id, sizeof S.hit[0].id, "%s", p->id);
    snprintf(S.hit[S.n].section, sizeof S.hit[0].section, "%s", section);
    if (asprintf(&rows[S.n], "%s%s%s\t%s", p->name, *section ? " › " : "", section, text) >= 0)
        S.n++;
}

static void search(void)
{
    char *rows[FOUND_MAX];
    S.n = 0;
    for (int pass = 0; pass < 2 && *QUERY; pass++)      /* pages called that first, then every line */
        for (int i = 0; i < N_BOOK; i++) {
            const HbPage *p = &BOOK[i];
            char *line = NULL, section[80] = "", both[400];
            size_t cap = 0;
            snprintf(both, sizeof both, "%s %s", p->name, p->what);
            if (!pass) {
                if (has_all(both, QUERY))
                    found_add(p, "", p->what, rows);
                continue;
            }
            FILE *f = page_open(p->id);
            while (f && getline(&line, &cap, f) >= 0 && *sx_trim(line))
                ;
            while (f && getline(&line, &cap, f) >= 0) {
                char *l = sx_trim(line);
                if (!strncmp(l, "== ", 3)) {
                    snprintf(section, sizeof section, "%s", l + 3);
                    if (has_all(section, QUERY))
                        found_add(p, section, "", rows);
                    continue;
                }
                size_t n = strlen(l) * 2 + 8;       /* room to spare */
                char *shown = malloc(n);
                if (!shown)
                    break;
                shown_line(l, shown, n);
                if (has_all(shown, QUERY))
                    found_add(p, section, shown, rows);
                free(shown);
            }
            free(line);
            if (f)
                fclose(f);
        }
    sx_list_set_items(S.list, (const char *const *) rows, S.n, -1);
    for (int i = 0; i < S.n; i++)
        free(rows[i]);
    form_show_group(S.form, G_PAGES, !*QUERY);
    form_show_group(S.form, G_FOUND, *QUERY != 0);
    sx_label_set(S.none, S.n ? "" : _("Nothing found."));
}

static void on_search(SxWidget *w, void *data)
{
    (void) data;
    snprintf(QUERY, sizeof QUERY, "%s", sx_entry_get(w));
    sx_trim(QUERY);
    search();
}

static void on_found(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= S.n)
        return;
    char to[60];
    snprintf(WANT, sizeof WANT, "%s", S.hit[i].section);
    snprintf(to, sizeof to, "doc:%s", S.hit[i].id);
    go(to);
}

static void build_first(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&S, 0, sizeof S);
    S.form = f;
    S.entry = sx_entry_new(win, QUERY, _("Search the Handbook…"));
    sx_entry_live(S.entry, 1);
    sx_entry_search(S.entry, 1);
    sx_entry_clearable(S.entry, 1);
    sx_widget_on_change(S.entry, on_search, NULL);
    form_wide(f, S.entry);
    form_group(f, G_PAGES);
    for (int g = 0; g < N_GROUPS; g++) {
        form_heading(f, GROUPS[g].title);
        if (!GROUPS[g].ids[0]) {
            Programs *p = calloc(1, sizeof *p);
            p->base.cls = &PROGRAMS;
            p->base.visible = 1;
            p->hot = -1;
            for (int i = 0; i < N_BOOK; i++)
                if (!grouped(BOOK[i].id))
                    p->p[p->n++] = &BOOK[i];
            sx_window_add(win, &p->base);
            form_wide(f, &p->base);
            continue;
        }
        Table *t = table_new(win, 2);
        for (int i = 0; GROUPS[g].ids[i]; i++) {
            const HbPage *p = page_of(GROUPS[g].ids[i]);
            char row[500];
            if (!p)
                continue;
            snprintf(row, sizeof row, "[%s > doc:%s] | %s", p->name, p->id, p->what);
            table_add(t, row, FACE_TEXT);
        }
        form_wide(f, &t->base);
    }
    form_group(f, G_FOUND);
    S.none = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, S.none);
    S.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(S.list, on_found, NULL);
    form_fill_down(f, S.list, 180);
    form_group(f, 0);
    search();
}

static void build(SysForm *f)
{
    book_read();
    if (!N_BOOK) {
        char m[1300];
        snprintf(m, sizeof m, _("The Handbook isn't installed (%s)."), book_dir());
        form_text(f, m);
        return;
    }
    const char *want = sys_page_tab();
    const HbPage *p = want && *want ? page_of(want) : NULL;
    if (p)
        build_page(f, p);
    else
        build_first(f);
}

/* ---- All keys: every page's "key: …" rows, page by page. No list of its own to keep ---- */
static void keys_of(SysForm *f, const HbPage *p, Chips *chips)
{
    SxWindow *win = form_window(f);
    FILE *fp = page_open(p->id);
    char *raw = NULL;
    size_t cap = 0;
    Table *t = NULL;
    while (fp && getline(&raw, &cap, fp) >= 0) {
        char *l = sx_trim(raw);
        if (strncmp(l, "key: ", 5))
            continue;
        if (!t) {
            char head[200];
            snprintf(head, sizeof head, "[%s > doc:%s]", p->name, p->id);
            SxWidget *h = para_new(win, head, FACE_BOLD);
            form_gap(f);
            form_wide(f, h);
            int k = chips_add(chips, p->name);
            if (k >= 0)
                chips->target[k] = h;
            t = table_new(win, 2);
            form_wide(f, &t->base);
        }
        table_add(t, l + 5, FACE_BOLD);
    }
    free(raw);
    if (fp)
        fclose(fp);
}

static void build_keys(SysForm *f)
{
    static const char *const FIRST[] = { "slynx-wm", "start" };     /* the desktop's own before the programs' */
    book_read();
    Chips *chips = chips_new(form_window(f));
    form_wide(f, &chips->base);
    for (int i = 0; i < 2; i++)
        if (page_of(FIRST[i]))
            keys_of(f, page_of(FIRST[i]), chips);
    for (int i = 0; i < N_BOOK; i++)
        if (strcmp(BOOK[i].id, FIRST[0]) && strcmp(BOOK[i].id, FIRST[1]))
            keys_of(f, &BOOK[i], chips);
}

const SysPage page_handbook = {
    .area = N_("Documentation"), .name = N_("Handbook"), .id = "doc/handbook",
    .words = "help documentation handbook manual getting started begin programs settings themes faq files ai",
    .about = "How slynx works, to read and to search.",
    .build = build,
};

const SysPage page_doc_keys = {
    .area = N_("Documentation"), .name = N_("All keys"), .id = "doc/keys",
    .words = "help documentation keys shortcuts keyboard copy paste terminal editor shell bash",
    .about = "Every key slynx and its programs know.",
    .build = build_keys,
};
