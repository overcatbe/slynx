/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Documentation: slynx's user documentation, one page per file in share/slynx/doc (data/doc in the
 * source), drawn in slynx's own look. The files are a small part of Markdown:
 *
 *   # Title            left out (the page has its title)
 *   ## Heading         a section
 *   a paragraph        lines up to an empty one, wrapped to the window
 *   - item             a bullet; lines indented under it belong to it
 *   | a | b |          a table, drawn in columns (its first row, the header, and |---| left out)
 *   **bold**, `code`   shown as plain text
 *   [words](page:id)   a link to a slynxsys page (its --page id): accent, underlined, a click goes
 *                      there ("so people can jump right there")
 *
 * SLYNX_DOCDIR (for trying the texts from the source tree) wins over the installed folder.
 *
 * Programs is a catalogue: each "## name: what it is" a block, the program's icon
 * left, its name, what it is and its text right; above them a row of all their icons, a click on
 * one goes to its block. A new program needs only its section (and its icon in the theme). */
#include "../sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>

#define MAX_ROWS 64
#define ROW_MAX 1600                    /* a table's row, in bytes: Greek letters take two each */

/* **, ` taken out */
static void plain(char *s)
{
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '`' || (p[0] == '*' && p[1] == '*')) {
            if (*p == '*')
                p++;
            continue;
        }
        *o++ = *p;
    }
    *o = 0;
}

static char *trimmed(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = 0;
    return s;
}

static SxWidget *text_new(SxWindow *win, const char *text);

/* ---- the Programs catalogue ---- */
#define CAT_MAX 40
#define CAT_ICON 56                     /* a block's icon, px at scale 1 */
#define ROW_ICON 40                     /* the row's */

typedef struct {
    SxWidget base;
    char name[64];
    int px;
    SxImage *im;
} ProgIcon;

static struct {
    int on, in_block, last_bullet;
    int icons;                          /* Programs, slynxsys: icons and blocks; the others: chips */
    char names[CAT_MAX][64];            /* every section, found before the page is built */
    char icon[CAT_MAX][80];             /* its icon's name (with icons) */
    int n_names;
    SxWidget *target[CAT_MAX];          /* each one's block, to go to */
    char name[64], tag[400], desc[48000];
    int n_blocks;
} CAT;

static void prog_icon_paint(SxWidget *w, SxCanvas *c)
{
    ProgIcon *p = (ProgIcon *) w;
    SxApp *a = w->win->app;
    int sz = sx_px(a, p->px);
    if (!p->im)
        p->im = sx_icon_load_ours(a, p->name, sz);
    if (!p->im) {                       /* no icon of its own yet: its letter */
        char letter[2];
        p->im = sx_icon_letter(a, p->name + (strncmp(p->name, "slynx", 5) ? 0 : 5), sz, letter);
    }
    sx_image_draw(c, p->im, w->x, w->y, sz, sz);
}

static void prog_icon_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_px(w->win->app, ((ProgIcon *) w)->px);
}

static void prog_icon_destroy(SxWidget *w)
{
    sx_image_free(((ProgIcon *) w)->im);
}

static const SxClass PROG_ICON = { .name = "program icon", .paint = prog_icon_paint, .size = prog_icon_size,
                                   .destroy = prog_icon_destroy };

static SxWidget *prog_icon(SxWindow *win, const char *name, int px)
{
    ProgIcon *p = calloc(1, sizeof *p);
    p->base.cls = &PROG_ICON;
    p->base.visible = 1;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->px = px;
    sx_window_add(win, &p->base);
    return &p->base;
}

SxWidget *sys_icon_new(SxWindow *win, const char *name, int px)
{
    return prog_icon(win, name, px);
}


/* the row of every section above them: its icon (Programs, slynxsys) or its name as a small chip
 * (the others); the mouse on an icon says its name, a click goes to the section. It flows to the
 * width it has, line after line. */
typedef struct {
    SxWidget base;
    SxImage *im[CAT_MAX];
    int hot;
} IconRow;

static int chip_pad(SxApp *a)
{
    return sx_px(a, 10);
}

/* each section's box in the row at this width (x, y from the row's corner); the row's height */
static int row_layout(SxWidget *w, int width, int *bx, int *by, int *bw, int *bh)
{
    SxApp *a = w->win->app;
    int gap = sx_px(a, 6), x = 0, y = 0, line = 0;
    for (int i = 0; i < CAT.n_names; i++) {
        int cw, ch;
        if (CAT.icons) {
            cw = ch = sx_px(a, ROW_ICON) + 2 * sx_px(a, a->theme.spacing);
        } else {
            cw = sx_text_width(a, a->font, CAT.names[i]) + 2 * chip_pad(a);
            ch = sx_font_height(a->font) + sx_px(a, 10);
        }
        if (x > 0 && x + cw > width) {
            x = 0;
            y += line + gap;
            line = 0;
        }
        if (bx)
            bx[i] = x, by[i] = y, bw[i] = cw, bh[i] = ch;
        x += cw + gap;
        if (ch > line)
            line = ch;
    }
    return CAT.n_names ? y + line : 0;
}

static void icon_row_paint(SxWidget *w, SxCanvas *c)
{
    IconRow *r = (IconRow *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int bx[CAT_MAX], by[CAT_MAX], bw[CAT_MAX], bh[CAT_MAX], sz = sx_px(a, ROW_ICON);
    row_layout(w, w->w, bx, by, bw, bh);
    for (int i = 0; i < CAT.n_names; i++) {
        int x = w->x + bx[i], y = w->y + by[i];
        XftColor back;
        sx_color_mix(a, &t->bg, &t->fg, i == r->hot && w->hover ? 2 * t->hover : CAT.icons ? 0 : t->hover, &back);
        if ((i == r->hot && w->hover) || !CAT.icons)
            sx_rrect(c, &back, x, y, bw[i], bh[i], sx_px(a, t->radius));
        if (!CAT.icons) {
            sx_text(c, a->font, i == r->hot && w->hover ? &t->accent : &t->fg, x + chip_pad(a),
                    y + (bh[i] - sx_font_height(a->font)) / 2, CAT.names[i]);
            continue;
        }
        if (!r->im[i])
            r->im[i] = sx_icon_load_ours(a, CAT.icon[i], sz);
        if (!r->im[i]) {
            char letter[2];
            r->im[i] = sx_icon_letter(a, CAT.names[i] + (strncmp(CAT.names[i], "slynx", 5) ? 0 : 5), sz, letter);
        }
        sx_image_draw(c, r->im[i], x + (bw[i] - sz) / 2, y + (bh[i] - sz) / 2, sz, sz);
    }
}

static int icon_row_height(SxWidget *w, int width)
{
    return row_layout(w, width, NULL, NULL, NULL, NULL);
}

static void icon_row_size(SxWidget *w, int *width, int *height)
{
    *width = sx_px(w->win->app, 300);
    *height = row_layout(w, w->w > 0 ? w->w : 100000, NULL, NULL, NULL, NULL);
}

static int icon_at(SxWidget *w, int x, int y, int *box)
{
    int bx[CAT_MAX], by[CAT_MAX], bw[CAT_MAX], bh[CAT_MAX];
    row_layout(w, w->w, bx, by, bw, bh);
    for (int i = 0; i < CAT.n_names; i++)
        if (x >= bx[i] && x < bx[i] + bw[i] && y >= by[i] && y < by[i] + bh[i]) {
            if (box)
                box[0] = bx[i], box[1] = by[i], box[2] = bw[i], box[3] = bh[i];
            return i;
        }
    return -1;
}

static void icon_row_motion(SxWidget *w, int x, int y)
{
    IconRow *r = (IconRow *) w;
    int box[4], i = icon_at(w, x, y, box);
    if (i != r->hot) {
        r->hot = i;
        if (i >= 0 && CAT.icons)        /* an icon says its name; a chip has it written */
            sx_tip(w, w->x + box[0], w->y + box[1], box[2], box[3], CAT.names[i]);
        else
            sx_tip_forget(w);
        sx_widget_redraw(w);
    }
}

static void icon_row_press(SxWidget *w, int x, int y, int button)
{
    int i = icon_at(w, x, y, NULL);
    sx_tip_forget(w);
    if (button != Button1 || i < 0 || !CAT.target[i] || !CAT.target[i]->scroll)
        return;
    SxApp *a = w->win->app;
    sx_scroll_to(CAT.target[i]->scroll, CAT.target[i]->cy - 2 * sx_px(a, a->theme.padding));
    sx_window_redraw(w->win);
}

static void icon_row_destroy(SxWidget *w)
{
    IconRow *r = (IconRow *) w;
    for (int i = 0; i < CAT_MAX; i++)
        sx_image_free(r->im[i]);
}

static const SxClass ICON_ROW = { .name = "section row", .paint = icon_row_paint, .size = icon_row_size,
                                  .motion = icon_row_motion, .press = icon_row_press, .destroy = icon_row_destroy,
                                  .height_for = icon_row_height };

/* a program's name: "slynx" plain, the rest in the accent colour, both bold */
typedef struct {
    SxWidget base;
    char name[64];
    int plain;                          /* sys_name_new: not a program's name: all of it plain */
} ProgName;

static int name_split(const char *n)    /* where its own part starts ("slynxterm" → 5, "millerSX" → 6) */
{
    int k = sx_brand_split(n);
    return k > 0 ? k : 0;
}

static void prog_name_paint(SxWidget *w, SxCanvas *c)
{
    ProgName *p = (ProgName *) w;
    SxApp *a = w->win->app;
    XftFont *f = a->font_heading ? a->font_heading : a->font_bold;
    int k = name_split(p->name), y = w->y + (w->h - sx_font_height(f)) / 2;
    if (p->plain)                       /* "Clock/slynxcal": the part after the last / */
        k = p->plain < 0 ? (int) strlen(p->name) : p->plain;
    sx_text_n(c, f, &a->theme.fg, w->x, y, p->name, k);
    sx_text(c, f, &a->theme.accent, w->x + sx_text_width_n(a, f, p->name, k), y, p->name + k);
}

static void prog_name_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    XftFont *f = a->font_heading ? a->font_heading : a->font_bold;
    *width = sx_text_width(a, f, ((ProgName *) w)->name);
    *height = sx_font_height(f);
}

static const SxClass PROG_NAME = { .name = "program name", .paint = prog_name_paint, .size = prog_name_size };

static SxWidget *prog_name(SxWindow *win, const char *name)
{
    ProgName *p = calloc(1, sizeof *p);
    p->base.cls = &PROG_NAME;
    p->base.visible = 1;
    snprintf(p->name, sizeof p->name, "%s", name);
    sx_window_add(win, &p->base);
    return &p->base;
}

SxWidget *sys_name_new(SxWindow *win, const char *name)
{
    SxWidget *w = prog_name(win, name);
    const char *s = strrchr(name, '/'), *own = s ? s + 1 : name;
    int k = sx_brand_split(own);
    ((ProgName *) w)->plain = k > 0 ? (int) (own - name) + k : -1;
    return w;
}

/* a program's block: its icon left; its name, what it is and its text beside it */
static void cat_emit(SysForm *f)
{
    if (!CAT.in_block)
        return;
    SxWindow *win = form_window(f);
    const char *icon_name = CAT.name;
    for (int i = 0; i < CAT.n_names; i++)
        if (!strcmp(CAT.names[i], CAT.name))
            icon_name = CAT.icon[i];
    SxWidget *icon = prog_icon(win, icon_name, CAT_ICON);
    CAT.tag[0] = (char) toupper((unsigned char) CAT.tag[0]);   /* "One place for every setting" */
    SxWidget *stack[3] = { prog_name(win, CAT.name), sx_label_new(win, CAT.tag, SX_LABEL_DIM),
                           text_new(win, CAT.desc) };
    form_beside(f, icon, stack, *CAT.desc ? 3 : 2);
    form_gap(f);
    for (int i = 0; i < CAT.n_names; i++)
        if (!strcmp(CAT.names[i], CAT.name))
            CAT.target[i] = icon;
    CAT.in_block = 0;
    CAT.desc[0] = 0;
}

/* ---- text with links: wraps like a paragraph; [words](page:id) drawn as a link, a click goes there ---- */
#define LINKS_MAX 24

typedef struct {
    int start, len;
    char id[96];
} Span;

typedef struct {
    int x, y, w, h, span;
} Hit;

typedef struct {
    SxWidget base;
    char *text;                         /* the words as shown, the links' words in place */
    Span sp[LINKS_MAX];
    int ns;
    Hit hit[LINKS_MAX * 4];             /* where each link's pieces were drawn */
    int nh, hot;
} LinkText;

/* "see [the page](page:system/sound)" → "see the page", one span */
static char *take_links(const char *in, Span *sp, int *ns)
{
    char *out = malloc(strlen(in) + 1);
    size_t o = 0;
    *ns = 0;
    for (const char *p = in; *p;) {
        const char *close = *p == '[' ? strstr(p, "](page:") : NULL;
        const char *end = close ? strchr(close + 7, ')') : NULL;
        const char *nl = strchr(p, '\n');
        if (close && end && (!nl || nl > end) && *ns < LINKS_MAX) {
            Span *s = &sp[(*ns)++];
            s->start = (int) o;
            s->len = (int) (close - p - 1);
            memcpy(out + o, p + 1, (size_t) s->len);
            o += (size_t) s->len;
            snprintf(s->id, sizeof s->id, "%.*s", (int) (end - close - 7), close + 7);
            p = end + 1;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return out;
}

static int span_at(LinkText *t, int i)  /* the link byte i is in, -1 none */
{
    for (int k = 0; k < t->ns; k++)
        if (i >= t->sp[k].start && i < t->sp[k].start + t->sp[k].len)
            return k;
    return -1;
}

/* lines as a paragraph wraps them; with c, drawn, the links' pieces remembered */
static int link_lines(LinkText *t, int width, SxCanvas *c)
{
    SxWidget *w = &t->base;
    SxApp *a = w->win->app;
    XftFont *f = a->font;
    int lh = sx_font_height(f), n = 0, hang = 0, bullet_w = sx_text_width(a, f, "•  ");
    if (c)
        t->nh = 0;
    const char *s = t->text;
    while (*s) {
        if (s == t->text || s[-1] == '\n')    /* a bullet: what wraps goes on under its text */
            hang = !strncmp(s, "•  ", strlen("•  ")) ? bullet_w : 0;
        int indent = s == t->text || s[-1] == '\n' ? 0 : hang;
        const char *end = s, *fit = NULL;
        while (*end && *end != '\n') {
            const char *we = end;
            while (*we == ' ')
                we++;
            while (*we && *we != ' ' && *we != '\n')
                we++;
            if (sx_text_width_n(a, f, s, (int) (we - s)) > width - indent && fit)
                break;
            fit = end = we;
        }
        if (c) {                        /* the line in pieces: plain, or one link's */
            int x = w->x + indent, y = w->y + n * lh;
            for (const char *q = s; q < end;) {
                int k = span_at(t, (int) (q - t->text));
                const char *r = q;
                while (r < end && span_at(t, (int) (r - t->text)) == k)
                    r++;
                int pw = sx_text_width_n(a, f, q, (int) (r - q));
                const XftColor *col = k < 0 ? &a->theme.fg : &a->theme.accent;
                sx_text_n(c, f, col, x, y, q, (int) (r - q));
                if (k >= 0) {
                    sx_fill(c, col, x, y + lh - sx_px(a, 2), pw, k == t->hot ? sx_px(a, 2) : 1);
                    if (t->nh < LINKS_MAX * 4)
                        t->hit[t->nh++] = (Hit) { x, y, pw, lh, k };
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
    return n;
}

static void link_paint(SxWidget *w, SxCanvas *c)
{
    link_lines((LinkText *) w, w->w, c);
}

static int link_height(SxWidget *w, int width)
{
    return link_lines((LinkText *) w, width, NULL) * sx_font_height(w->win->app->font);
}

static void link_size(SxWidget *w, int *width, int *height)
{
    *width = sx_text_width(w->win->app, w->win->app->font, ((LinkText *) w)->text);
    *height = sx_font_height(w->win->app->font);
}

static int link_under(LinkText *t, int x, int y)    /* x, y in the window */
{
    for (int i = 0; i < t->nh; i++)
        if (x >= t->hit[i].x && x < t->hit[i].x + t->hit[i].w && y >= t->hit[i].y && y < t->hit[i].y + t->hit[i].h)
            return t->hit[i].span;
    return -1;
}

static void link_motion(SxWidget *w, int x, int y)
{
    LinkText *t = (LinkText *) w;
    int k = link_under(t, x + w->x, y + w->y);
    if (k == t->hot)
        return;
    t->hot = k;
    static Cursor hand;
    Display *d = w->win->app->dpy;
    if (!hand)
        hand = XCreateFontCursor(d, 60);        /* XC_hand2: a link */
    if (k >= 0)
        XDefineCursor(d, w->win->win, hand);
    else
        XUndefineCursor(d, w->win->win);
    sx_widget_redraw(w);
}

static void link_press(SxWidget *w, int x, int y, int button)
{
    LinkText *t = (LinkText *) w;
    int k = button == Button1 ? link_under(t, x + w->x, y + w->y) : -1;
    if (k >= 0) {
        XUndefineCursor(w->win->app->dpy, w->win->win);
        sys_go(t->sp[k].id);
    }
}

static void link_destroy(SxWidget *w)
{
    free(((LinkText *) w)->text);
}

static const SxClass LINK_TEXT = { .name = "text with links", .paint = link_paint, .size = link_size,
                                   .motion = link_motion, .press = link_press, .destroy = link_destroy,
                                   .height_for = link_height };

/* a paragraph: with links, the link text; without, the usual one */
static SxWidget *text_new(SxWindow *win, const char *text)
{
    if (!strstr(text, "](page:"))
        return sx_para_new(win, text, SX_LABEL_NORMAL);
    LinkText *t = calloc(1, sizeof *t);
    t->base.cls = &LINK_TEXT;
    t->base.visible = 1;
    t->hot = -1;
    t->text = take_links(text, t->sp, &t->ns);
    sx_window_add(win, &t->base);
    return &t->base;
}

/* the text so far (a paragraph or a bullet) onto the page */
static void flush(SysForm *f, char *buf, int bullet)
{
    if (!*buf)
        return;
    plain(buf);
    if (CAT.on && CAT.in_block) {       /* the catalogue: into the program's block */
        size_t k = strlen(CAT.desc);
        snprintf(CAT.desc + k, sizeof CAT.desc - k, "%s%s%s", !k ? "" : bullet && CAT.last_bullet ? "\n" : "\n\n",
                 bullet ? "•  " : "", buf);
        CAT.last_bullet = bullet;
        buf[0] = 0;
        return;
    }
    char line[8300];
    snprintf(line, sizeof line, "%s%s", bullet ? "•  " : "", buf);
    form_wide(f, text_new(form_window(f), line));
    buf[0] = 0;
}

/* a table: a list in columns, as tall as its rows */
static void table(SysForm *f, char rows[][ROW_MAX], int n)
{
    if (!n)
        return;
    SxWindow *win = form_window(f);
    SxApp *a = win->app;
    const char *items[MAX_ROWS];
    for (int i = 0; i < n; i++)
        items[i] = rows[i];
    SxWidget *l = sx_list_new(win, items, n, -1);
    int rh = sx_font_height(a->font) + 2 * sx_px(a, a->theme.spacing);
    double scale = sx_px(a, 1000) / 1000.0;
    form_tall(f, l, (int) (n * rh / scale) + 4);
}

/* a slynxsys section's icon from its English heading: "Remote machines" → slynxsys-remote (draw.py's NAV) */
static void page_icon(const char *heading, char *out, size_t n)
{
    char first[64];
    snprintf(first, sizeof first, "%s", heading);
    first[strcspn(first, " ")] = 0;
    for (char *q = first; *q; q++)
        *q = (char) tolower((unsigned char) *q);
    snprintf(out, n, "slynxsys-%s", first);
}

static void build(SysForm *f)
{
    const SysPage *pg = form_page(f);
    const char *dir = getenv("SLYNX_DOCDIR");
    char path[1024];
    const char *base = dir && *dir ? dir : SLYNX_DATADIR "/doc", *name = strchr(pg->id, '/') + 1;
    snprintf(path, sizeof path, "%s/%s.md", base, name);       /* the documentation is in English only */
    FILE *fp = fopen(path, "r");
    if (!fp) {
        char m[1200];
        snprintf(m, sizeof m, _("This page's text isn't installed (%s)."), path);
        form_text(f, m);
        return;
    }
    char raw[4096], buf[8192] = "";
    char rows[MAX_ROWS][ROW_MAX];
    int bullet = 0, n_rows = 0, header_done = 0;
    memset(&CAT, 0, sizeof CAT);
    CAT.on = 1;                         /* every page a catalogue */
    int slynxsys_doc = !strcmp(pg->id, "doc/slynxsys");
    CAT.icons = !strcmp(pg->id, "doc/programs") || slynxsys_doc;
    while (fgets(raw, sizeof raw, fp) && CAT.n_names < CAT_MAX)  /* its sections first: the row needs them */
        if (!strncmp(raw, "## ", 3)) {
            char *n = raw + 3;
            n[strcspn(n, CAT.icons ? ":\n" : "\n")] = 0;
            plain(n);
            int k = CAT.n_names++;
            snprintf(CAT.names[k], sizeof CAT.names[0], "%s", trimmed(n));
            if (slynxsys_doc)
                page_icon(CAT.names[k], CAT.icon[k], sizeof CAT.icon[0]);
            else {                      /* one field of CAT into another: through a copy */
                char name[sizeof CAT.icon[0]];
                snprintf(name, sizeof name, "%s", CAT.names[k]);
                memcpy(CAT.icon[k], name, sizeof name);
            }
        }
    rewind(fp);
    while (fgets(raw, sizeof raw, fp)) {
        int indented = raw[0] == ' ';
        char *l = trimmed(raw);
        if (*l != '|' && n_rows) {          /* a table ended */
            table(f, rows, n_rows);
            n_rows = 0;
        }
        if (*l != '|')
            header_done = 0;
        if (!*l) {
            flush(f, buf, bullet);
            bullet = 0;
            continue;
        }
        if (l[0] == '#' && l[1] == ' ')
            continue;                       /* the title: the page has it */
        if (!strncmp(l, "## ", 3) && CAT.on) {     /* a section: its block (or heading) starts */
            flush(f, buf, bullet);
            bullet = 0;
            if (n_rows) {
                table(f, rows, n_rows);
                n_rows = 0;
            }
            if (CAT.in_block) {
                cat_emit(f);
            } else if (!CAT.n_blocks) {             /* before the first: the row of them all */
                IconRow *r = calloc(1, sizeof *r);
                r->base.cls = &ICON_ROW;
                r->base.visible = 1;
                r->hot = -1;
                sx_window_add(form_window(f), &r->base);
                form_wide(f, &r->base);
                form_gap(f);
            }
            plain(l);
            if (!CAT.icons) {                       /* a heading of its own: the chips go to it */
                CAT.n_blocks++;
                SxWidget *h = sx_label_new(form_window(f), trimmed(l + 3), SX_LABEL_HEADING);
                if (CAT.n_blocks > 1)
                    form_gap(f);
                form_wide(f, h);
                for (int i = 0; i < CAT.n_names; i++)
                    if (!strcmp(CAT.names[i], trimmed(l + 3)))
                        CAT.target[i] = h;
                continue;
            }
            char *colon = strchr(l + 3, ':');
            snprintf(CAT.tag, sizeof CAT.tag, "%s", colon ? trimmed(colon + 1) : "");
            if (colon)
                *colon = 0;
            snprintf(CAT.name, sizeof CAT.name, "%s", trimmed(l + 3));
            CAT.in_block = 1;
            CAT.last_bullet = 0;
            CAT.n_blocks++;
            continue;
        }
        if (!strncmp(l, "## ", 3)) {
            flush(f, buf, bullet);
            bullet = 0;
            plain(l);
            form_heading(f, l + 3);
            continue;
        }
        if (*l == '|') {
            flush(f, buf, bullet);
            bullet = 0;
            if (!header_done) {             /* the header row */
                header_done = 1;
                continue;
            }
            if (strspn(l, "|-: ") == strlen(l))
                continue;                   /* |---|---| */
            /* | a | b | → a\tb */
            char row[ROW_MAX] = "";
            size_t o = 0;
            char *cell = l + 1;
            for (char *bar; (bar = strchr(cell, '|')); cell = bar + 1) {
                *bar = 0;
                char *c = trimmed(cell);
                plain(c);
                o += (size_t) snprintf(row + o, o < sizeof row ? sizeof row - o : 0, "%s%s", o ? "\t" : "", c);
                if (o >= sizeof row)
                    break;
            }
            if (n_rows < MAX_ROWS)
                snprintf(rows[n_rows++], sizeof rows[0], "%s", row);
            continue;
        }
        if (l[0] == '-' && l[1] == ' ') {
            flush(f, buf, bullet);
            bullet = 1;
            snprintf(buf, sizeof buf, "%s", l + 2);
            continue;
        }
        if (bullet && !indented) {          /* a line not under the bullet: a new paragraph */
            flush(f, buf, bullet);
            bullet = 0;
        }
        size_t k = strlen(buf);
        snprintf(buf + k, sizeof buf - k, "%s%s", k ? " " : "", l);
    }
    flush(f, buf, bullet);
    cat_emit(f);
    if (n_rows)
        table(f, rows, n_rows);
    fclose(fp);
}

/* ---- Icons: slynx's own icon theme, every icon with its name ----
 * Read from the installed theme (share/icons/slynx), or next to SLYNX_DOCDIR (data/icons/slynx)
 * when trying from the source. A grid of a fixed number of columns, so its height doesn't depend
 * on the width; names too long for a cell are cut in the middle. */

#define ICON_COLS 6

typedef struct {
    SxWidget base;
    int n;
    char **names;
    SxImage **img;
    void (*pick)(const char *name);     /* to choose one (Change icon…); NULL: only to look at */
    const char *now;                    /* the one chosen now, or NULL */
    int at;                             /* the one under the mouse, or the keyboard's; -1 none */
} IconGrid;

static int icon_cell_h(SxApp *a)
{
    XftFont *small = a->font_small ? a->font_small : a->font;
    return sx_px(a, 32) + sx_font_height(small) + 3 * sx_px(a, a->theme.spacing);
}

static void grid_paint(SxWidget *w, SxCanvas *c)
{
    IconGrid *g = (IconGrid *) w;
    SxApp *a = w->win->app;
    XftFont *small = a->font_small ? a->font_small : a->font;
    int cw = w->w / ICON_COLS, ch = icon_cell_h(a), px = sx_px(a, 32), sp = sx_px(a, a->theme.spacing);
    for (int i = 0; i < g->n; i++) {
        int x = w->x + (i % ICON_COLS) * cw, y = w->y + (i / ICON_COLS) * ch;
        int chosen = g->now && !strcmp(g->now, g->names[i]), at = g->pick && i == g->at && (w->hover || w->focus);
        if (at)
            sx_rrect(c, &a->theme.surface, x, y, cw, ch, sx_px(a, a->theme.radius));
        if (chosen || (at && w->focus))
            sx_rrect_border(c, at ? &a->theme.surface : &a->theme.bg, chosen ? &a->theme.accent : &a->theme.focus, x, y,
                            cw, ch, sx_px(a, a->theme.radius), sx_px(a, 2));
        if (g->img[i])
            sx_image_draw(c, g->img[i], x + (cw - px) / 2, y + sp, px, px);
        char fit[256];
        sx_text_fit_middle(a, small, g->names[i], cw - 2 * sp > 1 ? cw - 2 * sp : 1, fit, sizeof fit);
        sx_text(c, small, &a->theme.dim, x + (cw - sx_text_width(a, small, fit)) / 2, y + 2 * sp + px, fit);
    }
}

static void grid_size(SxWidget *w, int *width, int *height)
{
    IconGrid *g = (IconGrid *) w;
    *width = sx_px(w->win->app, 600);
    *height = (g->n + ICON_COLS - 1) / ICON_COLS * icon_cell_h(w->win->app);
}

static void grid_destroy(SxWidget *w)
{
    IconGrid *g = (IconGrid *) w;
    for (int i = 0; i < g->n; i++) {
        free(g->names[i]);
        if (g->img[i])
            sx_image_free(g->img[i]);
    }
    free(g->names);
    free(g->img);
}

/* the icon at x, y (inside the grid), -1 none */
static int grid_at(IconGrid *g, int x, int y)
{
    int cw = g->base.w / ICON_COLS, ch = icon_cell_h(g->base.win->app);
    if (x < 0 || y < 0 || cw < 1 || x / cw >= ICON_COLS)
        return -1;
    int i = y / ch * ICON_COLS + x / cw;
    return i < g->n ? i : -1;
}

static void grid_motion(SxWidget *w, int x, int y)
{
    IconGrid *g = (IconGrid *) w;
    int at = grid_at(g, x, y);
    if (g->pick && at != g->at) {
        g->at = at;
        sx_widget_redraw(w);
    }
}

static void grid_press(SxWidget *w, int x, int y, int button)
{
    IconGrid *g = (IconGrid *) w;
    int at = grid_at(g, x, y);
    if (g->pick && button == Button1 && at >= 0)
        g->pick(g->names[at]);
}

static int grid_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    IconGrid *g = (IconGrid *) w;
    if (!g->pick)
        return 0;
    int at = g->at < 0 ? 0 : g->at;
    if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
        g->pick(g->names[at]);
        return 1;
    }
    int to = ks == XK_Right ? at + 1 : ks == XK_Left ? at - 1 : ks == XK_Down ? at + ICON_COLS
           : ks == XK_Up ? at - ICON_COLS : -2;
    if (to == -2)
        return 0;
    if (g->at < 0)                      /* the first key: the first icon, no step yet */
        to = 0;
    if (to >= 0 && to < g->n)
        g->at = to;
    sx_widget_redraw(w);
    return 1;
}

static const SxClass ICON_GRID = { .name = "icon grid", .paint = grid_paint, .size = grid_size, .press = grid_press,
                                   .motion = grid_motion, .key = grid_key, .destroy = grid_destroy };

static int svg_only(const struct dirent *d)
{
    const char *dot = strrchr(d->d_name, '.');
    return d->d_name[0] != '.' && dot && !strcmp(dot, ".svg");
}

/* name starts with one of "a-|b-" (NULL: any) */
static int has_prefix(const char *name, const char *prefixes)
{
    if (!prefixes)
        return 1;
    for (const char *p = prefixes; *p;) {
        size_t l = strcspn(p, "|");
        if (!strncmp(name, p, l))
            return 1;
        p += l + (p[l] == '|');
    }
    return 0;
}

/* the icons of one folder of the theme (apps, places …), sorted by name, only those starting with one
 * of prefixes (NULL: all); NULL when there are none */
static SxWidget *icon_grid(SxWindow *win, const char *theme_dir, const char *sub, const char *prefixes)
{
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/scalable/%s", theme_dir, sub);
    struct dirent **list;
    int n = scandir(dir, &list, svg_only, alphasort);
    if (n <= 0)
        return NULL;
    IconGrid *g = calloc(1, sizeof *g);
    g->names = calloc((size_t) n, sizeof *g->names);
    g->img = calloc((size_t) n, sizeof *g->img);
    int k = 0;
    for (int i = 0; i < n; i++) {
        char path[1600];
        snprintf(path, sizeof path, "%s/%s", dir, list[i]->d_name);
        *strrchr(list[i]->d_name, '.') = 0;
        if (has_prefix(list[i]->d_name, prefixes)) {
            g->img[k] = sx_image_load(win->app, path, sx_px(win->app, 32));
            g->names[k++] = strdup(list[i]->d_name);
        }
        free(list[i]);
    }
    free(list);
    if (!k) {
        free(g->names), free(g->img), free(g);
        return NULL;
    }
    g->n = k;
    g->at = -1;
    g->base.cls = &ICON_GRID;
    g->base.visible = 1;
    sx_window_add(win, &g->base);
    return &g->base;
}

/* every icon, part by part; pick: called with the one clicked (NULL: only to look at) */
static void icon_parts(SysForm *f, void (*pick)(const char *name), const char *now)
{
    const char *doc = getenv("SLYNX_DOCDIR");
    char theme[1100];
    if (doc && *doc)
        snprintf(theme, sizeof theme, "%s/../icons/slynx", doc);
    else
        snprintf(theme, sizeof theme, "%s/../icons/slynx", SLYNX_DATADIR);
    /* every folder of the theme; categories/ in the groups of Your menu's Icon… (tools/icons/draw.py) */
    static const char *const PARTS[][3] = {
        { "apps", N_("Programs"), NULL }, { "places", N_("Places"), NULL },
        { "categories", N_("Menu categories"), "applications-" }, { "categories", N_("Useful"), "cat-" },
        { "categories", N_("Funny"), "fun-" }, { "categories", N_("Weather"), "weather-" },
        { "categories", N_("Sport"), "sport-" }, { "categories", N_("Music"), "music-" },
        { "categories", N_("Nature"), "nature-" }, { "categories", N_("Animals"), "animal-" },
        { "categories", N_("Fun languages"), "lolcat-|pirate-|wizard-" }, { "categories", N_("Wienerisch"), "wien-" },
        { "categories", N_("slynxsys"), "slynxsys-" }, { "actions", N_("Actions"), NULL },
        { "status", N_("Status"), NULL }, { "mimetypes", N_("Files"), NULL }, { "emblems", N_("Emblems"), NULL },
        { "letters", N_("Letters"), NULL },
    };
    int shown = 0;
    for (size_t i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) {
        SxWidget *g = icon_grid(form_window(f), theme, PARTS[i][0], PARTS[i][2]);
        if (!g)
            continue;
        form_heading(f, PARTS[i][1]);
        ((IconGrid *) g)->pick = pick;
        ((IconGrid *) g)->now = now;
        g->focusable = pick != NULL;
        form_wide(f, g);
        shown++;
    }
    if (!shown) {
        char m[1300];
        snprintf(m, sizeof m, _("The icons aren't installed (%s)."), theme);
        form_text(f, m);
    }
}

static void build_icons(SysForm *f)
{
    form_text(f, N_("slynx's own icons, in your theme's colours. Every one is drawn on a 32 × 32 grid with "
                 "straight lines and 45° cuts; a program without one of its own shows its first letter."));
    icon_parts(f, NULL, NULL);
}

/* ---- Change icon… (a window's menu; slynxsys --icon): the same icons, one to click for a program ---- */
static struct {
    SysDialog *dlg;
    char key[2][64], now[128];          /* the program's lines in the settings (its windows' class, its
                                         * desktop file or ""), and the icon there */
} PICK;

static void icon_picked(const char *name)
{
    for (int i = 0; i < 2; i++)
        if (name && *PICK.key[i])
            sx_setting_put(SX_PROGRAM_ICONS, PICK.key[i], name);
        else if (*PICK.key[i])
            sx_setting_remove(SX_PROGRAM_ICONS, PICK.key[i]);
    if (sx_settings_save(sys_app(), SX_PROGRAM_ICONS)) {   /* and told: title bars, slynxbar, the tray */
        sys_dialog_close(PICK.dlg);
        return;
    }
    char t[200];
    snprintf(t, sizeof t, _("Couldn't save %s."), "~/.config/slynx/" SX_PROGRAM_ICONS);
    sys_dialog_status(PICK.dlg, t);
}

static void icon_as_it_comes(SxWidget *w, void *data)
{
    (void) w; (void) data;
    icon_picked(NULL);
}

void icon_window(const char *cls, const char *name, const char *id)
{
    char title[200];
    snprintf(title, sizeof title, _("Icon for “%s”"), name);
    sx_program_icon_key(cls, PICK.key[0], sizeof PICK.key[0]);
    sx_program_icon_key(id, PICK.key[1], sizeof PICK.key[1]);
    const char *now = sx_setting_get(SX_PROGRAM_ICONS, PICK.key[0]);
    snprintf(PICK.now, sizeof PICK.now, "%s", now ? now : "");
    PICK.dlg = sys_dialog_new(title, NULL, 760, 600, NULL, NULL);
    icon_parts(sys_dialog_form(PICK.dlg), icon_picked, PICK.now);
    sys_dialog_button(PICK.dlg, _("As it comes"), SX_BUTTON_NORMAL, icon_as_it_comes);
    sys_dialog_ready(PICK.dlg);         /* in the middle (slynx-wm): by the mouse, on a bar, its foot was behind it */
}

/* ---- About slynx: which slynx this is, and Copy for a bug report ---- */
static void on_copy_version(SxWidget *w, void *data)
{
    (void) data;
    char v[512];
    sx_version_text(v, sizeof v);
    sx_clip_set(w->win->app, v, 0);
    sys_status(_("Copied: paste it into your bug report."));
}

static void build_about(SysForm *f)
{
    SxWindow *win = form_window(f);
    const SxVersion *v = sx_version();
    const char *const NAMES[] = { N_("Version"), N_("Build"), N_("Built"), N_("Built on") };
    const char *const VALUES[] = { v->version, v->build, v->built, v->built_on };
    form_heading(f, "slynx");
    for (int i = 0; i < 4; i++) {
        SxWidget *l = sx_label_new(win, VALUES[i], SX_LABEL_NORMAL);
        form_line(f, NAMES[i], &l, 1);
    }
    SxWidget *copy = sx_button_new(win, _("Copy"), SX_BUTTON_NORMAL);
    sx_widget_on_change(copy, on_copy_version, NULL);
    form_line(f, NULL, &copy, 1);
    char after[64];                     /* built from git between two versions: "0.4.2-12-g82b773f" */
    int n;
    if (sscanf(v->build, "%63[0-9.]-%d-g", after, &n) == 2 && n > 0) {
        char s[200];
        snprintf(s, sizeof s, ngettext("This build is %d change after %s.", "This build is %d changes after %s.",
                                       (unsigned long) n), n, after);
        form_text(f, s);
    }
}

const SysPage page_doc_about = {
    .area = N_("Documentation"), .name = N_("About slynx"), .id = "doc/about",
    .words = "about version build release bug report copy slynx",
    .about = "Which slynx this is.",
    .build = build_about,
};

const SysPage page_doc_icons = {
    .area = N_("Documentation"), .name = N_("Icons"), .id = "doc/icons",
    .words = "help documentation icons icon theme pictures symbols programs files folders letters",
    .about = "slynx's own icons, every one with its name.",
    .build = build_icons,
};

const SysPage page_doc_start = {
    .area = N_("Documentation"), .name = N_("Getting started"), .id = "doc/start",
    .words = "help documentation manual start begin desktop windows super slynxcontrol menu log out notifications",
    .about = "How slynx works: the desktop, windows, where things are.",
    .build = build,
};

const SysPage page_doc_keys = {
    .area = N_("Documentation"), .name = N_("Keys"), .id = "doc/keys",
    .words = "help documentation keys shortcuts keyboard copy paste terminal editor shell bash",
    .about = "Every key slynx and its programs know.",
    .build = build,
};

const SysPage page_doc_programs = {
    .area = N_("Documentation"), .name = N_("Programs"), .id = "doc/programs",
    .words = "help documentation programs slynxterm slynxedit slynxtraffic slynxlock slynxnote terminal editor",
    .about = "The programs that come with slynx.",
    .build = build,
};

const SysPage page_doc_slynxsys = {
    .area = N_("Documentation"), .name = N_("slynxsys"), .id = "doc/slynxsys",
    .words = "help documentation settings slynxsys pages",
    .about = "What each page of slynxsys is for.",
    .build = build,
};

const SysPage page_doc_themes = {
    .area = N_("Documentation"), .name = N_("Themes"), .id = "doc/themes",
    .words = "help documentation themes colours colors fonts appearance look",
    .about = "How slynx looks, and how to change it.",

    .build = build,
};
