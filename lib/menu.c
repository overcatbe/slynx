/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Menus: a list of items in a popup window, with submenus that open beside it.
 *
 * The first menu takes the mouse and the keyboard (a grab) but lets its submenus have their own
 * events. A click anywhere outside all of them closes everything. Choosing an item closes
 * everything first and then calls its action, so the action may open windows of its own.
 *
 * A menu is at most three quarters of its monitor tall. A longer one scrolls: the wheel, a strip
 * with an arrow at the top and the bottom (the mouse resting on it scrolls), and the keys keep the
 * picked item in view. */
#include "slynx.h"
#include <ctype.h>
#include <X11/keysym.h>
#include <stdlib.h>
#include <string.h>

enum { IT_ITEM, IT_CHECK, IT_SUB, IT_SEP };

typedef struct {
    int kind;
    char *label;
    int on;                     /* a check item's tick */
    SxMenu *sub;
    SxMenuAction act;
    void *data;
    int off;                    /* greyed out: shown, can't be chosen */
    int dim;                    /* quiet, but chosen like any (a minimised window in slynxbar's group) */
    char *icon;                 /* sx_menu_icon: a theme's icon name, or a file */
    SxImage *im;                /* …read at the menu's size when first painted */
    int im_tried;
    int dot;                    /* sx_menu_color: a round dot in dot_rgb where the icon goes */
    XRenderColor dot_rgb;
} Item;

struct SxMenu {
    SxApp *app;
    Item *items;
    int n, cap;
    SxMenu *parent, *child;     /* while open: the one we came from, the one opened from us */
    SxWindow *win;
    SxWidget *view;             /* the one widget in it (its data: this menu) */
    int x, y;                   /* where it is on the screen */
    int hot;                    /* the item under the mouse or picked with the keys, -1 none */
    Time opened;
    int scrolls;                /* longer than it may be: the strips are there, it scrolls */
    int top;                    /* how far it is scrolled, in pixels of the items */
    int strip_timer, strip_dir; /* the mouse resting on a strip: the timer, -1 up / 1 down */
    void (*on_done)(SxMenu *m, void *data);
    void *done_data;
};

/* ---- building ---- */
SxMenu *sx_menu_new(SxApp *app)
{
    SxMenu *m = calloc(1, sizeof *m);
    m->app = app;
    m->hot = -1;
    return m;
}

static Item *add(SxMenu *m, int kind, const char *label)
{
    if (m->n == m->cap) {
        m->cap = m->cap ? 2 * m->cap : 16;
        m->items = realloc(m->items, m->cap * sizeof *m->items);
    }
    Item *it = &m->items[m->n++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    it->label = strdup(label ? label : "");
    return it;
}

void sx_menu_add(SxMenu *m, const char *label, SxMenuAction act, void *data)
{
    Item *it = add(m, IT_ITEM, label);
    it->act = act;
    it->data = data;
}

void sx_menu_add_check(SxMenu *m, const char *label, int on, SxMenuAction act, void *data)
{
    Item *it = add(m, IT_CHECK, label);
    it->on = on;
    it->act = act;
    it->data = data;
}

void sx_menu_add_sub(SxMenu *m, const char *label, SxMenu *sub)
{
    add(m, IT_SUB, label)->sub = sub;
    sub->parent = NULL;         /* set when it opens */
}

void sx_menu_icon(SxMenu *m, const char *icon)
{
    if (!m->n || !icon || !*icon)
        return;
    Item *it = &m->items[m->n - 1];
    free(it->icon);
    it->icon = strdup(icon);
}

/* the item added last gets a round dot in this colour (#rrggbb) where an icon goes: a tag's, a list's */
void sx_menu_color(SxMenu *m, const char *hex)
{
    if (!m->n || !hex || hex[0] != '#' || strlen(hex) != 7)
        return;
    Item *it = &m->items[m->n - 1];
    unsigned rgb = (unsigned) strtoul(hex + 1, NULL, 16);
    it->dot = 1;
    it->dot_rgb = (XRenderColor) { (unsigned short) (((rgb >> 16) & 0xff) * 257),
                                   (unsigned short) (((rgb >> 8) & 0xff) * 257),
                                   (unsigned short) ((rgb & 0xff) * 257), 0xffff };
}

void sx_menu_add_separator(SxMenu *m)
{
    if (m->n && m->items[m->n - 1].kind != IT_SEP)
        add(m, IT_SEP, NULL);
}

void sx_menu_disable(SxMenu *m, int item)
{
    if (item >= 0 && item < m->n)
        m->items[item].off = 1;
}

void sx_menu_dim(SxMenu *m, int item)
{
    if (item >= 0 && item < m->n)
        m->items[item].dim = 1;
}

int sx_menu_count(SxMenu *m)
{
    return m->n;
}

void sx_menu_free(SxMenu *m)
{
    if (!m)
        return;
    if (m->strip_timer)
        sx_after_cancel(m->app, m->strip_timer);
    for (int i = 0; i < m->n; i++) {
        free(m->items[i].label);
        free(m->items[i].icon);
        if (m->items[i].im)
            sx_image_free(m->items[i].im);
        if (m->items[i].kind == IT_SUB)
            sx_menu_free(m->items[i].sub);
    }
    free(m->items);
    free(m);
}

void sx_menu_on_done(SxMenu *m, void (*done)(SxMenu *m, void *data), void *data)
{
    m->on_done = done;
    m->done_data = data;
}

/* ---- sizes ---- */
static int item_h(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_pt(a, 3.75);
}

static int sep_h(SxApp *a)
{
    return 2 * sx_pt(a, 3) + 1;
}

static int has_checks(SxMenu *m)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i].kind == IT_CHECK)
            return 1;
    return 0;
}

static int has_icons(SxMenu *m)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i].icon || m->items[i].dot)
            return 1;
    return 0;
}

static int icon_px(SxApp *a)            /* an item's icon: a little taller than its letters */
{
    return sx_font_height(a->font) + sx_pt(a, 1.5);
}

/* the room left of the labels: a tick's, or the icons' (every label lined up after them) */
static int gutter(SxMenu *m)
{
    SxApp *a = m->app;
    int g = has_checks(m) ? sx_pt(a, 18) : sx_space(a, SX_TO_LABEL);
    if (has_icons(m)) {
        int gi = icon_px(a) + 2 * sx_space(a, SX_TO_LABEL);
        if (gi > g)
            g = gi;
    }
    return g;
}

/* "Label\tCtrl+N": the key after a tab is drawn on the right, dim */
static const char *key_of(const char *label)
{
    const char *tab = strchr(label, '\t');
    return tab ? tab + 1 : NULL;
}

static int label_len(const char *label)
{
    const char *tab = strchr(label, '\t');
    return tab ? (int) (tab - label) : (int) strlen(label);
}

static void measure(SxMenu *m, int *w, int *h)
{
    SxApp *a = m->app;
    int widest = 0, keys = 0;
    *h = 2;                     /* the 1 px border, top and bottom */
    for (int i = 0; i < m->n; i++) {
        if (m->items[i].kind == IT_SEP) {
            *h += sep_h(a);
            continue;
        }
        *h += item_h(a);
        const char *l = m->items[i].label, *k = key_of(l);
        int tw = sx_text_width_n(a, a->font, l, label_len(l));
        if (tw > widest)
            widest = tw;
        if (k && sx_text_width(a, a->font, k) > keys)
            keys = sx_text_width(a, a->font, k);
    }
    *w = 2 + gutter(m) + widest + sx_pt(a, 36);    /* room for the ▸ of a submenu */
    if (keys)
        *w += keys;
}

static int height_of(SxMenu *m, int i)
{
    return m->items[i].kind == IT_SEP ? sep_h(m->app) : item_h(m->app);
}

/* where item i starts among the items (0 = the first), scrolling aside */
static int content_y(SxMenu *m, int i)
{
    int y = 0;
    for (int k = 0; k < i; k++)
        y += height_of(m, k);
    return y;
}

/* ---- scrolling: the items show between the strips, moved up by top ---- */
static int strip_h(SxApp *a)
{
    return sx_pt(a, 12);
}

static int body_top(SxMenu *m)        /* where the items' part of the window starts */
{
    return 1 + (m->scrolls ? strip_h(m->app) : 0);
}

static int body_h(SxMenu *m)          /* and how tall it is */
{
    int h = (m->win ? m->win->h : 0) - 2 - (m->scrolls ? 2 * strip_h(m->app) : 0);
    return h > 0 ? h : 0;
}

static int max_top(SxMenu *m)
{
    int over = content_y(m, m->n) - body_h(m);
    return m->scrolls && over > 0 ? over : 0;
}

/* item i in the window */
static int item_y(SxMenu *m, int i)
{
    return body_top(m) + content_y(m, i) - m->top;
}

/* -1 the strip at the top, 1 the one at the bottom, 0 neither */
static int strip_at(SxMenu *m, int y)
{
    if (!m->scrolls)
        return 0;
    return y < body_top(m) ? -1 : y >= body_top(m) + body_h(m) ? 1 : 0;
}

static int item_at(SxMenu *m, int y)
{
    if (strip_at(m, y))
        return -1;
    int top = body_top(m) - m->top;
    for (int i = 0; i < m->n; i++) {
        int h = height_of(m, i);
        if (y >= top && y < top + h)
            return m->items[i].kind == IT_SEP || m->items[i].off ? -1 : i;
        top += h;
    }
    return -1;
}

/* a long menu gets three quarters of its monitor at most */
static int fit_h(SxMenu *m, int px, int py, int h, int *scrolls)
{
    int ax, ay, aw, ah;
    sx_screen_area(m->app, px, py, &ax, &ay, &aw, &ah);
    int most = ah * 3 / 4;
    *scrolls = h > most;
    return *scrolls ? most : h;
}

/* ---- drawing ---- */
static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    SxMenu *m = data;
    if (!m)                     /* closed, going */
        return;
    SxApp *a = m->app;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->border, 0, 0, w->w, w->h);
    sx_fill(c, &t->bg, 1, 1, w->w - 2, w->h - 2);
    int ih = item_h(a), g = gutter(m), pad = sx_space(a, SX_TO_LABEL);
    int b0 = body_top(m), b1 = b0 + body_h(m);
    for (int i = 0; i < m->n; i++) {
        Item *it = &m->items[i];
        int y = item_y(m, i);
        if (y + height_of(m, i) <= b0 || y >= b1)
            continue;           /* scrolled out of sight */
        if (it->kind == IT_SEP) {
            sx_fill(c, &t->border, pad, y + sep_h(a) / 2, w->w - 2 * pad, 1);
            continue;
        }
        int hot = i == m->hot || (m->child && it->sub == m->child);
        if (hot) {
            XftColor tint;
            sx_color_mix(a, &t->bg, &t->accent, 22, &tint);
            sx_fill(c, &tint, 1, y, w->w - 2, ih);
        }
        int ty = y + (ih - sx_font_height(a->font)) / 2;
        if (it->icon) {
            int isz = icon_px(a);
            if (!it->im && !it->im_tried) {
                it->im = sx_icon_load(a, it->icon, isz);
                it->im_tried = 1;
            }
            if (it->im)
                sx_image_draw(c, it->im, 1 + pad, y + (ih - isz) / 2, isz, isz);
        }
        if (it->dot) {                  /* sx_menu_color: its colour as a dot, where an icon would be */
            int isz = icon_px(a);
            XftColor dc;
            dc.pixel = 0;
            dc.color = it->dot_rgb;
            sx_circle(c, &dc, 1 + pad + isz / 2.0, y + ih / 2.0, isz * 0.32);
        }
        sx_text_n(c, a->font, it->off ? &t->disabled : it->dim && !hot ? &t->dim : &t->fg, 1 + g, ty, it->label,
                  label_len(it->label));
        const char *key = key_of(it->label);
        if (key)
            sx_text(c, a->font, it->off ? &t->disabled : &t->dim,
                    w->w - 1 - sx_pt(a, 12) - sx_text_width(a, a->font, key), ty, key);
        double cy = y + ih / 2.0, s = sx_pt(a, 3), lw = sx_stroke(s, 0.375);
        if (it->kind == IT_CHECK && it->on) {
            double cx = 1 + g / 2.0;
            sx_line(c, &t->accent, cx - s, cy, cx - s / 3, cy + s * 0.7, lw);
            sx_line(c, &t->accent, cx - s / 3, cy + s * 0.7, cx + s, cy - s * 0.8, lw);
        }
        if (it->kind == IT_SUB) {          /* ▸ as two strokes */
            double cx = w->w - pad - s;
            sx_line(c, hot ? &t->fg : &t->dim, cx - s / 2, cy - s, cx + s / 2, cy, lw);
            sx_line(c, hot ? &t->fg : &t->dim, cx + s / 2, cy, cx - s / 2, cy + s, lw);
        }
    }
    if (!m->scrolls)
        return;
    /* the strips, over whatever item reaches into them: an arrow each, dim at the end */
    int sh = strip_h(a);
    double s = sx_pt(a, 3), lw = sx_stroke(s, 0.375), cx = w->w / 2.0;
    for (int k = 0; k < 2; k++) {
        int y0 = k ? w->h - 1 - sh : 1, dir = k ? 1 : -1;
        int can = dir < 0 ? m->top > 0 : m->top < max_top(m);
        sx_fill(c, &t->bg, 1, y0, w->w - 2, sh);
        double cy = y0 + sh / 2.0, tip = cy + dir * s / 2, back = cy - dir * s / 2;
        sx_line(c, can ? &t->fg : &t->disabled, cx - s, back, cx, tip, lw);
        sx_line(c, can ? &t->fg : &t->disabled, cx, tip, cx + s, back, lw);
    }
}

/* ---- opening and closing ---- */
static SxMenu *root_of(SxMenu *m)
{
    while (m->parent)
        m = m->parent;
    return m;
}

static void close_one(SxMenu *m)
{
    if (m->child)
        close_one(m->child);
    if (m->strip_timer) {
        sx_after_cancel(m->app, m->strip_timer);
        m->strip_timer = 0;
    }
    if (m->win) {
        /* the window goes only after this event, and the menu may be freed before that (its owner's
         * on_done): whatever still reaches the window (a mouse move queued behind the click, a
         * redraw) must not find the menu any more */
        m->win->on_destroy = NULL;
        m->win->on_outside = NULL;
        m->win->data = NULL;
        if (m->win->grab && m->parent && m->parent->win)    /* pressed here, the mouse is back over the parent: */
            m->parent->win->grab = m->parent->view;         /* letting go chooses there */
        if (m->view)
            m->view->data = NULL;
        m->view = NULL;
        sx_window_close(m->win);
        m->win = NULL;
    }
    if (m->parent && m->parent->child == m)
        m->parent->child = NULL;
    m->hot = -1;
}

static void close_all(SxMenu *m)
{
    SxMenu *r = root_of(m);
    int was_open = r->win != NULL;
    close_one(r);
    if (was_open && r->on_done)
        r->on_done(r, r->done_data);
}

/* move the items by dy pixels; 1 = they moved. An open submenu closes (it belonged to a row that
 * moved away). */
static int scroll_by(SxMenu *m, int dy)
{
    int top = m->top + dy, most = max_top(m);
    if (top > most)
        top = most;
    if (top < 0)
        top = 0;
    if (top == m->top)
        return 0;
    m->top = top;
    if (m->child)
        close_one(m->child);
    sx_window_redraw(m->win);
    return 1;
}

/* the picked item fully in view */
static void show_item(SxMenu *m, int i)
{
    if (!m->scrolls || i < 0)
        return;
    int y = content_y(m, i), h = height_of(m, i);
    if (y < m->top)
        scroll_by(m, y - m->top);
    else if (y + h > m->top + body_h(m))
        scroll_by(m, y + h - (m->top + body_h(m)));
}

/* the mouse rests on a strip: it scrolls a little, every 30 ms, while the pointer stays there */
static void strip_tick(SxApp *app, void *data)
{
    SxMenu *m = data;
    m->strip_timer = 0;
    if (!m->win)
        return;
    Window r, ch;
    int x, y, wx, wy;
    unsigned mask;
    XQueryPointer(app->dpy, app->root, &r, &ch, &x, &y, &wx, &wy, &mask);
    x -= m->x, y -= m->y;
    if (x < 0 || x >= m->win->w || strip_at(m, y) != m->strip_dir)
        return;
    if (scroll_by(m, m->strip_dir * (item_h(app) / 3 + 1)))
        m->strip_timer = sx_after(app, 30, strip_tick, m);
}

static const SxClass VIEW;

static void open_at(SxMenu *m, SxMenu *parent, int x, int y, Time t);

static void open_child(SxMenu *m, int i)
{
    Item *it = &m->items[i];
    if (it->kind != IT_SUB || m->child == it->sub)
        return;
    if (m->child)
        close_one(m->child);
    if (!it->sub->n)
        return;
    int w, h;
    measure(m, &w, &h);
    int cw, ch;
    measure(it->sub, &cw, &ch);
    int ax, ay, aw, ah;         /* its monitor, less the margin */
    sx_screen_area(m->app, m->x, m->y, &ax, &ay, &aw, &ah);
    int x = m->x + m->win->w - 1;
    if (x + cw > ax + aw)       /* no room on the right: open to the left */
        x = m->x - cw + 1;
    open_at(it->sub, m, x, m->y + item_y(m, i) - 1, CurrentTime);
}

static void choose(SxMenu *m, int i)
{
    Item *it = &m->items[i];
    if (it->kind == IT_SUB) {
        open_child(m, i);
        if (m->child) {
            m->child->hot = -1;
            for (int k = 0; k < m->child->n && m->child->hot < 0; k++)
                if (m->child->items[k].kind != IT_SEP && !m->child->items[k].off)
                    m->child->hot = k;
            sx_window_redraw(m->child->win);
        }
        return;
    }
    if (it->kind == IT_CHECK)
        it->on = !it->on;
    SxMenuAction act = it->act;
    void *data = it->data;
    close_all(m);
    if (act)
        act(m, i, data);
}

/* the menu's one widget covers its whole window */
static void view_motion(SxWidget *wd, int x, int y)
{
    (void) x;
    SxMenu *m = wd->data;
    if (!m)                     /* closed, going */
        return;
    int s = strip_at(m, y);
    if (s && !m->strip_timer) {             /* resting on a strip: scroll that way */
        m->strip_dir = s;
        m->strip_timer = sx_after(m->app, 30, strip_tick, m);
    }
    int i = item_at(m, y);
    if (i == m->hot)
        return;
    m->hot = i;
    if (i >= 0 && m->items[i].kind == IT_SUB)
        open_child(m, i);
    else if (m->child && i >= 0)
        close_one(m->child);
    sx_window_redraw(m->win);
}

/* the same with a button held down: letting go chooses the item under the mouse, so the colour goes along.
 * Outside nothing is chosen, nothing is coloured */
static void view_drag(SxWidget *wd, int x, int y)
{
    SxMenu *m = wd->data;
    if (!m)
        return;
    if (x >= 0 && y >= 0 && x < wd->w && y < wd->h) {
        view_motion(wd, x, y);
    } else if (m->hot >= 0) {
        m->hot = -1;
        sx_window_redraw(m->win);
    }
}

static void view_release(SxWidget *wd, int x, int y, int inside)
{
    (void) x;
    SxMenu *m = wd->data;
    /* the release of the click that opened the menu isn't a choice */
    if (!m || !inside || root_of(m)->opened == 0)
        return;
    int i = item_at(m, y);
    if (i >= 0)
        choose(m, i);
}

static void view_press(SxWidget *wd, int x, int y, int button)
{
    (void) x; (void) y; (void) button;
    if (wd->data)
        root_of(wd->data)->opened = 1;  /* from now on a release chooses */
}

/* keys arrive at the first menu (it has the keyboard); the deepest open one acts on them */
static int view_key(SxWidget *wd, KeySym ks, const char *text, unsigned state)
{
    SxMenu *m = wd->data;
    if (!m)
        return 1;
    while (m->child)
        m = m->child;
    int dir = 0, jump = 0;
    switch (ks) {
    case XK_Up: dir = -1; break;
    case XK_Down: dir = 1; break;
    case XK_Home: case XK_KP_Home: jump = -2; break;
    case XK_End: case XK_KP_End: jump = 2; break;
    case XK_Page_Up: case XK_KP_Page_Up: jump = -1; break;
    case XK_Page_Down: case XK_KP_Page_Down: jump = 1; break;
    case XK_Right:
        if (m->hot >= 0 && m->items[m->hot].kind == IT_SUB)
            choose(m, m->hot);
        return 1;
    case XK_Left:
        if (m->parent)
            close_one(m);
        else
            return 1;
        sx_window_redraw(m->parent ? m->parent->win : root_of(wd->data)->win);
        return 1;
    case XK_Escape:
        if (m->parent)
            close_one(m);
        else
            close_all(m);
        return 1;
    case XK_Return: case XK_KP_Enter: case XK_space:
        root_of(m)->opened = 1;
        if (m->hot >= 0)
            choose(m, m->hot);
        return 1;
    default: {
        /* a letter: the next item starting with it (again: the one after), round to the top */
        size_t tl = text ? strlen(text) : 0;
        if (!tl || (unsigned char) text[0] < 0x20 || (state & (ControlMask | Mod1Mask)))
            return 1;
        for (int k = 1; k <= m->n; k++) {
            int i = ((m->hot < 0 ? -1 : m->hot) + k + m->n) % m->n;
            const Item *it = &m->items[i];
            if (it->kind == IT_SEP || it->off || !it->label)
                continue;
            const char *l = it->label;
            int same = tl == 1 ? tolower((unsigned char) l[0]) == tolower((unsigned char) text[0])
                               : !strncmp(l, text, tl);
            if (same) {
                m->hot = i;
                show_item(m, m->hot);
                sx_window_redraw(m->win);
                break;
            }
        }
        return 1;
    }
    }
    if (jump) {
        /* Home / End: the first or last item; Page Up / Down: a page's worth of rows on, no wrap */
        int rows = m->scrolls ? body_h(m) / item_h(m->app) - 1 : m->n;
        int from = jump == -2 ? m->n : jump == 2 ? -1 : m->hot < 0 ? (jump < 0 ? m->n : -1) : m->hot;
        int to = jump == -2 ? 0 : jump == 2 ? m->n - 1 : from + jump * (rows > 1 ? rows : 1);
        if (to < 0)
            to = 0;
        if (to > m->n - 1)
            to = m->n - 1;
        int step = jump < 0 ? 1 : -1, pick = -1;    /* the nearest item that can be chosen, back towards from */
        for (int i = to; i >= 0 && i < m->n && pick < 0; i += step)
            if (m->items[i].kind != IT_SEP && !m->items[i].off)
                pick = i;
        if (pick < 0)               /* none that way: onwards */
            for (int i = to; i >= 0 && i < m->n && pick < 0; i -= step)
                if (m->items[i].kind != IT_SEP && !m->items[i].off)
                    pick = i;
        if (pick >= 0)
            m->hot = pick;
    } else {
        for (int k = 1; k <= m->n; k++) {
            int i = ((m->hot < 0 ? (dir > 0 ? -1 : 0) : m->hot) + dir * k + 2 * m->n) % m->n;
            if (m->items[i].kind != IT_SEP && !m->items[i].off) {
                m->hot = i;
                break;
            }
        }
    }
    show_item(m, m->hot);
    sx_window_redraw(m->win);
    return 1;
}

/* the wheel over a long menu */
static int view_scroll(SxWidget *wd, int x, int y, int dir)
{
    (void) x;
    SxMenu *m = wd->data;
    if (!m || !m->scrolls)
        return 0;
    if (!scroll_by(m, dir * 3 * item_h(m->app)))
        return 1;               /* at the end: nothing else should scroll either */
    m->hot = item_at(m, y);     /* the row now under the mouse */
    return 1;
}

static const SxClass VIEW = { .name = "menu", .motion = view_motion, .drag = view_drag, .press = view_press,
                              .release = view_release, .key = view_key, .scroll = view_scroll };

static void on_outside(SxWindow *w, void *data)
{
    (void) w;
    close_all(data);
}

static void on_gone(SxWindow *w, void *data)
{
    (void) w;
    SxMenu *m = data;
    m->win = NULL;
}

/* how big it opens; a long one as tall as it will be on the monitor under the mouse */
void sx_menu_size(SxMenu *m, int *w, int *h)
{
    measure(m, w, h);
    Window r, ch;
    int x, y, wx, wy, scrolls;
    unsigned mask;
    XQueryPointer(m->app->dpy, m->app->root, &r, &ch, &x, &y, &wx, &wy, &mask);
    *h = fit_h(m, x, y, *h, &scrolls);
}

static void open_at(SxMenu *m, SxMenu *parent, int x, int y, Time t)
{
    SxApp *a = m->app;
    int w, h;
    measure(m, &w, &h);
    h = fit_h(m, x, y, h, &m->scrolls);         /* a long one scrolls */
    m->top = 0;
    sx_fit_on_screen(a, x, y, &x, &y, w, h);    /* on its monitor, off the edge */
    m->x = x;
    m->y = y;
    m->parent = parent;
    m->child = NULL;
    if (parent)
        parent->child = m;
    m->win = sx_popup_new(a, m->x, m->y, w, h, paint, NULL, m);
    if (!m->win)
        return;
    m->win->popup = parent ? SX_POPUP_SUBMENU : SX_POPUP_MENU;
    m->win->on_outside = on_outside;
    m->win->on_destroy = on_gone;
    m->opened = parent ? m->opened : (t ? 0 : 1);
    SxWidget *view = calloc(1, sizeof *view);
    view->cls = &VIEW;
    view->visible = view->focusable = 1;
    view->data = m;
    m->view = view;
    sx_window_add(m->win, view);
    sx_widget_place(view, 0, 0, w, h);
    sx_window_focus(m->win, view);
}

/* open it at x, y on the screen. clicked: it was opened by a mouse press (whose release then
 * doesn't choose anything); 0 when opened by a key. */
void sx_menu_popup(SxMenu *m, int x, int y, int clicked)
{
    m->hot = -1;
    open_at(m, NULL, x, y, clicked ? 1 : 0);
}

void sx_menu_popup_at_pointer(SxMenu *m, int clicked)
{
    Window r, ch;
    int x, y, wx, wy;
    unsigned mask;
    XQueryPointer(m->app->dpy, m->app->root, &r, &ch, &x, &y, &wx, &wy, &mask);
    sx_menu_popup(m, x, y, clicked);
}
