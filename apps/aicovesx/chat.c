/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The chat: your words on the right in the accent colour, the persona's on the left on the surface,
 * notes (an error, a hint) in between without a bubble. Text wraps at words; a word longer than the
 * bubble (a link) is broken between characters. Each message keeps its wrapped lines for the width
 * it was last drawn at, so an answer streaming in measures only itself again, not the whole chat.
 * The wheel scrolls, and so does the bar on the right, in a strip of its own beside the bubbles: dragged,
 * or a click above or below it jumps there. While you're at the bottom it stays there as text comes, scrolled up it stays
 * where you are. Right-click a message: Copy. The persona's answers in markdown (md.c); yours and
 * notes as they are. An answer's thinking sits in a fold at its top, dim: open while the model
 * thinks, shut once the answer begins, a click opens or shuts it. Only shown: not copied, not sent.
 * The mouse marks words, in one message or across several (dragged past the edge it scrolls), a double
 * click one word: the selection of X (a middle click pastes it), Copy in the menu, Ctrl+C (the window's).
 * A long chat's summary ("So far", longchat.c) is a box at the top, with a line where it ends. */
#define _GNU_SOURCE
#include "chat.h"
#include "md.h"
#include "persona.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* wrapped lines of a text: where each begins, how long it is */
typedef struct {
    int *start, *count, n, cap;
    int wrap_w;                     /* the width they are for; -1 = measure again */
    int w;                          /* the widest */
} Lines;

typedef struct {
    int who;
    long id;                        /* its own number while it's in a chat, never given twice */
    char *text;
    size_t len, cap;
    int wrap_w;                     /* the width it's laid out for; -1 = measure again */
    Lines ln;                       /* yours and notes: the text's lines */
    int text_w;                     /* the widest line (the bubble's width) */
    char *think;                    /* an answer's thinking, NULL none */
    size_t think_len, think_cap;
    int think_open;                 /* its fold open */
    Lines tl;                       /* its lines (while open) */
    int think_hw;                   /* the fold's line: its width */
    char *head;                     /* a participant's: who and when, NULL none (chat_add_from) */
    const ChatFace *face;           /* in front of it, NULL none */
    int shade;                      /* …and which shade: sx_tag_colour's */
    int work;                       /* …with the icons to write and check under it (chat_work) */
    const char *waits;              /* …not sent yet: dim, with this hint (chat_waits), NULL sent */
    SxImage *im;                    /* a picture: as shown (loaded the first time it's drawn) */
    int marks;                      /* 👍 👎 ★ done on it (1 << CHAT_A_UP …) */
    int sound;                      /* an answer with its sound made: ▶ under it */
    int im_box;                     /* the size it was loaded for */
    MdLayout md;                    /* an answer: laid out as markdown (for wrap_w) */
    char *pic;                      /* yours: a picture that goes with it (its name in the chat's folder) */
    SxImage *pim;                   /* …as shown (small) */
    char *made;                     /* what it was made with (JSON: switches, search, picture, sound), NULL none */
    char *answers;                  /* yours: its other answers, each with what was written after it (JSON), NULL none */
    int ans_n, ans_at;              /* how many with the one shown, which that is (from 0) */
} Msg;

/* a place in the chat's words: the message, its thinking (0) or its text (1), the byte in what's shown */
typedef struct {
    int m, part, at;
} Place;

typedef struct {
    SxWidget base;
    Msg *m;
    int n, cap;
    int offset;                     /* pixels scrolled from the top */
    int stick;                      /* at the bottom: stays there as text comes */
    Place sel_a, sel_b;             /* the words marked: where it began, where the mouse is (the same: none) */
    int selecting, sel_x, sel_y;    /* the mouse held: where it is */
    int sel_stuck;                  /* the chat was at its bottom then */
    int press_x, press_y, sel_timer;    /* where it was pressed; scrolling while it's past the edge */
    Time click_at;
    int bar_drag, bar_grab, bar_hot;    /* the bar held: where on it; the mouse by it: drawn wider */
    char *empty;
    int menu_msg;
    char dir[1024];                 /* where pictures' names are from (the persona's folder) */
    char mode[MODE_NAME];           /* the persona's mode in this chat, "" none */
    SxImage *edit_icon;             /* the icon at a picture's corner */
    SxImage *act_icon[CHAT_N_ACTIONS];  /* the icons under messages */
    int listen;                     /* answers get 🔊 */
    int hide_tags;                  /* [laughing] … in answers: for the voice, not shown */
    void (*on_remember)(SxWidget *w, int i, int which, void *data);
    void *remember_data;
    int remember_first;             /* the menu's first Remember item */
    const char *picture_icon;       /* the icon in a picture's corner; NULL the pencil */
    int hover_msg;                  /* the message under the mouse, -1 none */
    int hot_head;                   /* the message whose who-and-when line it's on, -1 none */
    void (*on_head)(SxWidget *w, int i, void *data);   /* a click on that line */
    void *head_data;
    void (*on_context)(SxWidget *w, int i, SxMenu *menu, void *data);  /* extra right-click items */
    void *context_data;
    void (*on_action)(SxWidget *w, int i, int action, void *data);
    int can_check, busy_act;        /* chat_work_state */
    long busy;
    int copy_only;                  /* chat_copy_only: under each message only Copy */
    void *action_data;
    void (*on_picture)(SxWidget *w, const char *picture, void *data);
    void *picture_data;
    MdFonts md_fonts;
    /* a long chat's summary (longchat.c), and its "So far" box at the top while it's valid */
    char *sum;
    int sum_covered, sum_edited;
    char sum_digest[17];
    int sofar;                      /* shown */
    char sofar_name[128];
    MdLayout sofar_md;
    int sofar_room;                 /* the width it's laid out for; -1 again */
    int link_top, edit_x0, edit_x1, drop_x0, drop_x1;   /* where its edit · drop were drawn */
    /* Story so far: folded unless opened; the older ones (chat.json's story) to look back at */
    int sofar_open;
    char **older;
    int nolder, view;               /* view: the older one shown, -1 the one in use */
    int head_top;                   /* where its title line was drawn */
    int old_x0, old_x1, new_x0, new_x1;     /* ◀ older · newer ▶ */
    char *answers;                  /* the same for an answer no message of yours is before, NULL none */
    int ans_n, ans_at;
} Chat;

/* ---- sizes ---- */
static int pad(SxApp *a) { return sx_space(a, SX_TO_LABEL); }
static int gap(SxApp *a) { return sx_pt(a, 7.5); }
static int strip(SxApp *a) { return sx_pt(a, 9); }         /* the bar's, on the right */
static int room_w(const Chat *c) { return c->base.w - strip(c->base.win->app); }    /* what the messages have */
static int bubble_room(Chat *c) { return room_w(c) * 3 / 4 - 2 * pad(c->base.win->app); }

static int utf8_next(const char *s, int i, int len)
{
    i++;
    while (i < len && ((unsigned char) s[i] & 0xC0) == 0x80)
        i++;
    return i;
}

static void add_line(Lines *m, int start, int count)
{
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 8;
        int *s = realloc(m->start, sizeof *s * (size_t) cap), *c;
        if (!s)
            return;
        m->start = s;
        if (!(c = realloc(m->count, sizeof *c * (size_t) cap)))
            return;
        m->count = c;
        m->cap = cap;
    }
    m->start[m->n] = start;
    m->count[m->n++] = count;
}

static void lines_free(Lines *l)
{
    free(l->start);
    free(l->count);
    *l = (Lines) { .wrap_w = -1 };
}

/* a text's lines at width room: at a newline, before a word that doesn't fit; a word longer
 * than the whole room is cut where it reaches the edge */
static void wrap(SxApp *a, XftFont *f, const char *t, int len, Lines *m, int room)
{
    if (m->wrap_w == room)
        return;
    m->wrap_w = room;
    m->n = 0;
    m->w = 0;
    if (!t)
        t = "";
    int s = 0;
    while (s <= len) {
        int end = s, fit = -1;
        while (end < len && t[end] != '\n') {
            int we = end;
            while (we < len && t[we] == ' ')
                we++;
            while (we < len && t[we] != ' ' && t[we] != '\n')
                we++;
            if (sx_text_measure(a, f, t + s, we - s) > room) {
                if (fit >= 0)
                    break;
                /* one word wider than the room: as many characters as fit */
                int k = s, last = s;
                while (k < we) {
                    int nk = utf8_next(t, k, len);
                    if (sx_text_measure(a, f, t + s, nk - s) > room && last > s)
                        break;
                    last = k = nk;
                }
                end = last;
                fit = end;
                break;
            }
            fit = end = we;
        }
        int w = sx_text_measure(a, f, t + s, end - s);
        if (w > m->w)
            m->w = w;
        add_line(m, s, end - s);
        if (end >= len)
            break;
        s = end;
        while (s < len && t[s] == ' ')
            s++;
        if (s >= len)                   /* only spaces after it (a word streaming in): no empty line */
            break;
        if (t[s] == '\n')
            s++;
        else if (s == end && fit < 0)   /* nothing fitted and nothing skipped: never stand still */
            s = utf8_next(t, s, len);
    }
}

static int is_note(const Msg *m) { return m->who == CHAT_NOTE || m->who == CHAT_INFO; }

/* a picture it looked at in your files, not one it painted: no window to paint it again */
static int looked_at(const Msg *m) { return m->made && strstr(m->made, "\"looked-at\"") != NULL; }

/* a picture's file: its name is from the chat's folder */
static void picture_path(Chat *c, const Msg *m, char *out, size_t n)
{
    if (m->text && m->text[0] == '/')
        snprintf(out, n, "%s", m->text);
    else
        snprintf(out, n, "%s/%s", c->dir, m->text ? m->text : "");
}

#define PICTURE_SIDE 225            /* a picture's longer side in the chat, pt (a click opens it whole) */

/* the room a picture has: that, or the chat's width and height when they're less */
static void picture_room(Chat *c, int *mw, int *mh)
{
    SxApp *a = c->base.win->app;
    *mw = room_w(c) - 2 * pad(a) - sx_pt(a, 6);
    *mh = c->base.h - 2 * gap(a);
    if (*mw > sx_pt(a, PICTURE_SIDE))
        *mw = sx_pt(a, PICTURE_SIDE);
    if (*mh > sx_pt(a, PICTURE_SIDE))
        *mh = sx_pt(a, PICTURE_SIDE);
    if (*mw < sx_pt(a, 60))
        *mw = sx_pt(a, 60);
    if (*mh < sx_pt(a, 60))
        *mh = sx_pt(a, 60);
}

/* a picture, loaded (again when the chat got much bigger) */
static void picture_load(Chat *c, Msg *m)
{
    if (m->who != CHAT_PICTURE)
        return;
    int mw, mh;
    picture_room(c, &mw, &mh);
    int box = mw > mh ? mw : mh;
    if (m->im && box <= m->im_box * 5 / 4)
        return;
    if (m->im)
        sx_image_free(m->im);
    char path[1400];
    picture_path(c, m, path, sizeof path);
    m->im = sx_pic_load(c->base.win->app, path, box);
    m->im_box = box;
}

/* as wide as its room, or as high when it's tall */
static void picture_size(Chat *c, Msg *m, int *w, int *h)
{
    SxApp *a = c->base.win->app;
    picture_load(c, m);
    if (!m->im || m->im->w < 1 || m->im->h < 1) {
        *w = sx_pt(a, 120);
        *h = sx_font_height(a->font_small);
        return;
    }
    int mw, mh;
    picture_room(c, &mw, &mh);
    int iw = mw, ih = (int) ((long) m->im->h * mw / m->im->w);
    if (ih > mh) {
        ih = mh;
        iw = (int) ((long) m->im->w * mh / m->im->h);
    }
    *w = iw;
    *h = ih;
}

static int icon_box(Chat *c) { return sx_pt(c->base.win->app, 30); }

/* an answer's thinking: the fold's line ("▸ Thinking"), and its words below while open */
static void think_label(const Msg *m, char *out, size_t n)
{
    snprintf(out, n, "%s %s", m->think_open ? "▾" : "▸", _("Thinking"));
}

static int think_line_h(SxApp *a) { return sx_font_height(a->font_small) + sx_pt(a, 3); }

int chat_face_size(SxApp *a) { return sx_font_height(a->font_bold) + sx_pt(a, 3); }

/* the room it takes, the gap to the name with it */
static int face_w(SxApp *a, const Msg *m) { return m->head && m->face ? chat_face_size(a) + sx_pt(a, 4.5) : 0; }

/* how tall the fold is (0: no thinking); its lines wrapped, its line measured */
static int think_height(Chat *c, Msg *m)
{
    SxApp *a = c->base.win->app;
    if (m->head) {                  /* who and when, in the fold's place */
        m->think_hw = face_w(a, m) + sx_text_width(a, a->font_bold, m->head);
        return sx_font_height(a->font_bold) + sx_pt(a, m->face ? 6 : 3);
    }
    if (!m->think_len)
        return 0;
    char label[80];
    think_label(m, label, sizeof label);
    m->think_hw = sx_text_width(a, a->font_small, label);
    int h = think_line_h(a);
    if (m->think_open) {
        wrap(a, a->font_small, m->think, (int) m->think_len, &m->tl, bubble_room(c));
        h += m->tl.n * sx_font_height(a->font_small) + sx_pt(a, 6);
    }
    return h;
}

/* a picture of yours with your message: small, in your bubble */
static void your_picture_size(Chat *c, Msg *m, int *w, int *h)
{
    SxApp *a = c->base.win->app;
    int box = sx_pt(a, 165);
    if (!m->pim) {
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", c->dir, m->pic);
        m->pim = sx_pic_load(a, path, box);
    }
    if (!m->pim || m->pim->w < 1 || m->pim->h < 1) {
        *w = box / 2;
        *h = sx_font_height(a->font_small);
        return;
    }
    if (m->pim->w >= m->pim->h) {
        *w = box;
        *h = (int) ((long) m->pim->h * box / m->pim->w);
    } else {
        *h = box;
        *w = (int) ((long) m->pim->w * box / m->pim->h);
    }
}

/* ---- the words marked ---- */
static int before(Place a, Place b)
{
    return a.m != b.m ? a.m < b.m : a.part != b.part ? a.part < b.part : a.at < b.at;
}

static int has_sel(const Chat *c) { return before(c->sel_a, c->sel_b) || before(c->sel_b, c->sel_a); }

static void sel_none(Chat *c)
{
    if (has_sel(c))
        sx_widget_redraw(&c->base);
    c->sel_a = c->sel_b = (Place) { 0, 0, 0 };
}

/* which bytes of message i's part are: 1, from … to */
static int sel_in(const Chat *c, int i, int part, int *from, int *to)
{
    Place a = c->sel_a, b = c->sel_b, p = { i, part, 0 };
    if (before(b, a))
        a = c->sel_b, b = c->sel_a;
    *from = a.m == i && a.part == part ? a.at : 0;
    p.at = *from;
    *to = b.m == i && b.part == part ? b.at : INT_MAX;
    return has_sel(c) && !before(p, a) && before(p, b);
}

/* an answer laid out anew as it comes: a mark that closed is gone from what's shown ("**so" is "so" now),
 * the place moves with its letter */
static int moved(const char *was, const char *now, int at)
{
    int j = 0;
    for (int i = 0; i < at && was[i]; i++)
        j += now[j] && now[j] == was[i];
    while (j && ((unsigned char) now[j] & 0xC0) == 0x80)
        j--;
    return j;
}

/* how tall a message is, its bubble included */
static int msg_height(Chat *c, Msg *m)
{
    SxApp *a = c->base.win->app;
    if (m->who == CHAT_PICTURE) {
        int w, h;
        picture_size(c, m, &w, &h);
        return h;
    }
    if (m->who == CHAT_MODEL) {     /* markdown, under its thinking's fold */
        int room = m->head ? room_w(c) - 4 * pad(a) : bubble_room(c);
        if (m->wrap_w != room) {
            char *bare = c->hide_tags && m->text ? md_drop_tags(m->text, m->len) : NULL;
            const char *t = bare ? bare : m->text ? m->text : "";
            int i = (int) (m - c->m), keep = has_sel(c) && (c->sel_a.m == i || c->sel_b.m == i);
            char *was = keep && m->md.shown ? strdup(m->md.shown) : NULL;
            md_layout(a, &c->md_fonts, t, bare ? (int) strlen(bare) : (int) m->len, room, &m->md);
            if (was && m->md.shown) {
                if (c->sel_a.m == i && c->sel_a.part)
                    c->sel_a.at = moved(was, m->md.shown, c->sel_a.at);
                if (c->sel_b.m == i && c->sel_b.part)
                    c->sel_b.at = moved(was, m->md.shown, c->sel_b.at);
            }
            free(was);
            free(bare);
            m->wrap_w = room;
        }
        int th = think_height(c, m), tw = m->md.w;
        if (th && m->think_hw > tw)
            tw = m->think_hw;
        if (th && m->think_open && m->tl.w > tw)
            tw = m->tl.w;
        m->text_w = m->head ? room : tw;
        return th + m->md.h + 2 * pad(a);
    }
    XftFont *f = is_note(m) ? a->font_small : a->font;
    wrap(a, f, m->text, (int) m->len, &m->ln, is_note(m) ? room_w(c) - 2 * pad(a) : bubble_room(c));
    m->text_w = m->ln.w;
    int lines = m->ln.n ? m->ln.n : 1, ph = 0;
    if (m->pic) {                   /* yours with a picture: it above the words */
        int pw;
        your_picture_size(c, m, &pw, &ph);
        if (pw > m->text_w)
            m->text_w = pw;
        if (!m->len)
            lines = 0;
        else
            ph += sx_pt(a, 4.5);
    }
    return ph + lines * sx_font_height(f) + (is_note(m) ? 0 : 2 * pad(a));
}

/* the icons under a message: their size, and which (yours / an answer) */
static int act_size(SxApp *a) { return sx_pt(a, 22.5); }
/* your message the one at i answers, -1 none */
static int question_of(const Chat *c, int i)
{
    for (i--; i >= 0 && c->m[i].who != CHAT_YOU;)
        i--;
    return i;
}

/* an answer that is only a picture (no words came): its last picture */
static int picture_answer(const Chat *c, int i)
{
    int u = question_of(c, i);
    if (u < 0 || c->m[i].who != CHAT_PICTURE)
        return 0;
    for (int k = u + 1; k < c->n && c->m[k].who != CHAT_YOU; k++)
        if (c->m[k].who == CHAT_MODEL || (k > i && c->m[k].who == CHAT_PICTURE))
            return 0;
    return 1;
}

static int acts_of(const Chat *c, const Msg *m, int *out)
{
    static const int YOU[] = { CHAT_A_COPY, CHAT_A_EDIT, CHAT_A_DELETE },
                     MODEL[] = { CHAT_A_COPY, CHAT_A_EDIT, CHAT_A_AGAIN, CHAT_A_UP, CHAT_A_DOWN, CHAT_A_STAR };
    if (m->head) {                  /* a participant's: Copy is in the menu */
        out[0] = CHAT_A_WRITE, out[1] = CHAT_A_CHECK;
        return m->work ? 2 : 0;
    }
    if (c->copy_only) {
        if ((m->who == CHAT_YOU || m->who == CHAT_MODEL) && m->len) {
            out[0] = CHAT_A_COPY;
            return 1;
        }
        return 0;
    }
    if (m->who == CHAT_YOU) {
        memcpy(out, YOU, sizeof YOU);
        /* the last one, nobody answered it (stopped, or the answer failed): answer it */
        int k = (int) (m - c->m) + 1;
        while (k < c->n && (c->m[k].who == CHAT_NOTE || c->m[k].who == CHAT_INFO))
            k++;
        if (k >= c->n) {
            out[3] = CHAT_A_AGAIN;
            return 4;
        }
        return 3;
    }
    if ((m->who == CHAT_MODEL && !m->len && m->think_len) || picture_answer(c, (int) (m - c->m))) {
        out[0] = CHAT_A_AGAIN;          /* only thinking, only a picture: answer again */
        out[1] = CHAT_A_DELETE;
        return 2;
    }
    if (m->who == CHAT_MODEL && m->len) {
        memcpy(out, MODEL, sizeof MODEL);
        int k = 6;
        if (c->listen && m->sound)      /* its sound: ▶ plays it */
            out[k++] = CHAT_A_PLAY;
        if (c->listen)
            out[k++] = CHAT_A_LISTEN;
        out[k++] = CHAT_A_DELETE;
        return k;
    }
    return 0;
}

/* ◀ 2/3 ▶ under an answer that has others, before its icons: how wide (0 none), its words, which and how many */
static int answers_w(const Chat *c, int i, char *label, size_t n, int *at, int *all)
{
    int u = question_of(c, i), k = u < 0 ? c->ans_n : c->m[u].ans_n, s = u < 0 ? c->ans_at : c->m[u].ans_at;
    if (k < 2 || c->m[i].who == CHAT_YOU)
        return 0;
    for (int j = i + 1; j < c->n && c->m[j].who != CHAT_YOU; j++)
        if (c->m[j].who == CHAT_MODEL)
            return 0;
    char t[40];
    snprintf(t, sizeof t, "%d/%d", s + 1, k);
    if (label)
        snprintf(label, n, "%s", t);
    if (at)
        *at = s;
    if (all)
        *all = k;
    SxApp *a = c->base.win->app;
    return 2 * act_size(a) + sx_text_width(a, a->font_small, t);
}

/* a message with its icon row */
static int full_height(Chat *c, Msg *m)
{
    int acts[CHAT_N_ACTIONS];
    return msg_height(c, m) + (!m->work && acts_of(c, m, acts) ? act_size(c->base.win->app) : 0);
}

/* the icons to write and check: in the row of the name, at its right end. From the message's own corner */
static void work_place(Chat *c, const Msg *m, int *x, int *y)
{
    SxApp *a = c->base.win->app;
    int p = pad(a), head = sx_font_height(a->font_bold), face = face_w(a, m) ? chat_face_size(a) : 0;
    *x = m->text_w + 2 * p - p / 2 - 2 * act_size(a);
    *y = p + ((face > head ? face : head) - act_size(a)) / 2;
}

/* ---- "So far": the summary's box at the top, a line where what it covers ends ---- */
static int saved_msg(const Msg *m)
{
    return (m->who == CHAT_YOU || m->who == CHAT_MODEL || m->who == CHAT_PICTURE) && m->len;
}

/* the message the summary's line goes above (-1 none) */
static int divider_at(Chat *c)
{
    if (!c->sofar || c->sum_covered <= 0 || !c->sofar_open)   /* a story of yours covers none */
        return -1;
    for (int i = 0, n = c->sum_covered; i < c->n; i++)
        if (saved_msg(&c->m[i]) && n-- == 0)
            return i;
    return -1;
}

/* the story shown: the one in use, or an older one looked at */
static const char *sofar_text(Chat *c)
{
    return c->view >= 0 && c->view < c->nolder ? c->older[c->view] : c->sum;
}

static int sofar_height(Chat *c)
{
    if (!c->sofar || !c->sum)
        return 0;
    SxApp *a = c->base.win->app;
    int p = pad(a), room = room_w(c) - 4 * p;
    if (!c->sofar_open)                 /* folded: its title line */
        return 2 * p + sx_font_height(a->font_bold);
    if (c->sofar_room != room) {
        const char *t = sofar_text(c);
        md_layout(a, &c->md_fonts, t, (int) strlen(t), room, &c->sofar_md);
        c->sofar_room = room;
    }
    return 2 * p + sx_font_height(a->font_bold) + sx_pt(a, 3) + c->sofar_md.h + sx_pt(a, 3) +
           sx_font_height(a->font_small);
}

static int divider_h(SxApp *a) { return sx_font_height(a->font_small); }

/* what comes before message i: the box (before the first), the line (before the first after it) */
static int extra_before(Chat *c, int i)
{
    SxApp *a = c->base.win->app;
    int h = 0;
    if (i == 0 && c->sofar)
        h += sofar_height(c) + gap(a);
    if (c->sofar && i == divider_at(c))
        h += divider_h(a) + gap(a);
    return h;
}

static int content_height(Chat *c)
{
    int h = gap(c->base.win->app);
    for (int i = 0; i < c->n; i++)
        h += extra_before(c, i) + full_height(c, &c->m[i]) + gap(c->base.win->app);
    return h;
}

static void sofar_paint(Chat *c, SxCanvas *cv, int y)
{
    SxWidget *w = &c->base;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int p = pad(a), bw = room_w(c) - 2 * p, bh = sofar_height(c);
    XftColor soft;
    sx_color_mix(a, &t->bg, &t->accent, 15, &soft);
    sx_rrect(cv, &soft, w->x + p, y, bw, bh, sx_line_px(a, t->radius > 0 ? t->radius : 6));
    XftColorFree(a->dpy, a->visual, a->cmap, &soft);
    int x = w->x + 2 * p, ty = y + p, hb = sx_font_height(a->font_bold);
    const char *head = c->sofar_open ? _("▾ Story so far") : _("▸ Story so far");
    sx_text(cv, a->font_bold, &t->fg, x, ty, head);
    c->head_top = ty - w->y;
    char what[400];
    if (c->view >= 0 && c->view < c->nolder)
        /* TRANSLATORS: an older summary looked at: which of how many */
        snprintf(what, sizeof what, _(" — an older one (%d of %d), not in use"), c->view + 1, c->nolder + 1);
    else if (c->sum_covered > 0)
        /* TRANSLATORS: the persona; how many messages the summary covers */
        snprintf(what, sizeof what, _(" — what %s knows of the first %d messages%s"), c->sofar_name, c->sum_covered,
                 c->sum_edited ? _(" (edited by you)") : "");
    else
        /* TRANSLATORS: the persona; a story you started yourself, covering no messages yet */
        snprintf(what, sizeof what, _(" — what %s knows, from you"), c->sofar_name);
    sx_text(cv, a->font_small, &t->dim, x + sx_text_width(a, a->font_bold, head),
            ty + (hb - sx_font_height(a->font_small)), what);
    c->link_top = -100000;
    c->edit_x0 = c->edit_x1 = c->drop_x0 = c->drop_x1 = -1;
    c->old_x0 = c->old_x1 = c->new_x0 = c->new_x1 = -1;
    if (!c->sofar_open)
        return;
    ty += hb + sx_pt(a, 3);
    md_paint(cv, a, &c->md_fonts, &c->sofar_md, x, ty, bw - 2 * p, &t->fg, 0, 0, NULL);
    ty += c->sofar_md.h + sx_pt(a, 3);
    /* the links: edit · drop on the one in use; ◀ older · newer ▶ while there are older ones */
    const char *dot = " · ";
    int dw = sx_text_width(a, a->font_small, dot), lx = x, any = 0;
    c->link_top = ty - w->y;
#define LINK(label, x0, x1)                                                                         \
    do {                                                                                            \
        if (any) {                                                                                  \
            sx_text(cv, a->font_small, &t->dim, lx, ty, dot);                                       \
            lx += dw;                                                                               \
        }                                                                                           \
        sx_text(cv, a->font_small, &t->accent, lx, ty, label);                                      \
        x0 = lx - w->x;                                                                             \
        lx += sx_text_width(a, a->font_small, label);                                               \
        x1 = lx - w->x;                                                                             \
        any = 1;                                                                                    \
    } while (0)
    int newest = c->view < 0 || c->view >= c->nolder;
    if (newest) {
        LINK(_("edit"), c->edit_x0, c->edit_x1);
        LINK(_("drop"), c->drop_x0, c->drop_x1);
    }
    if (c->nolder && (newest || c->view > 0))
        LINK(_("◀ older"), c->old_x0, c->old_x1);
    if (!newest)
        LINK(_("newer ▶"), c->new_x0, c->new_x1);
#undef LINK
}

static void divider_paint(Chat *c, SxCanvas *cv, int y)
{
    SxWidget *w = &c->base;
    SxApp *a = w->win->app;
    char line[300];
    snprintf(line, sizeof line, _("— above this line %s sees only the summary —"), c->sofar_name);
    int tw = sx_text_width(a, a->font_small, line);
    sx_text(cv, a->font_small, &a->theme.dim, w->x + (room_w(c) - tw) / 2, y, line);
}

static void clamp(Chat *c)
{
    int most = content_height(c) - c->base.h;
    if (most < 0)
        most = 0;
    if (c->stick || c->offset > most)
        c->offset = most;
    if (c->offset < 0)
        c->offset = 0;
    c->stick = c->offset >= most && !c->selecting;  /* (words being marked don't run away) */
}

/* the bar: where along the chat, how long; 0 when all of it fits */
static int bar_box(Chat *c, int *by, int *bh)
{
    SxApp *a = c->base.win->app;
    int total = content_height(c), h = c->base.h, inset = sx_pt(a, 1.5), track = h - 2 * inset;
    if (total <= h || track <= 0)
        return 0;
    *bh = (int) ((long long) track * h / total);
    if (*bh < sx_pt(a, 24))
        *bh = sx_pt(a, 24) < track ? sx_pt(a, 24) : track;
    *by = inset + (int) ((long long) (track - *bh) * c->offset / (total - h));
    return 1;
}

static int on_bar(Chat *c, int x)
{
    int by, bh;
    return x >= room_w(c) && x < c->base.w && bar_box(c, &by, &bh);
}

/* the bar's top at y: the chat follows; right at the bottom it stays there again as text comes */
static void bar_to(Chat *c, int y)
{
    int by, bh, inset = sx_pt(c->base.win->app, 1.5);
    if (!bar_box(c, &by, &bh))
        return;
    int way = c->base.h - 2 * inset - bh, most = content_height(c) - c->base.h;
    y -= inset;
    y = y < 0 ? 0 : y > way ? way : y;
    c->stick = 0;
    c->offset = way > 0 ? (int) ((long long) most * y / way) : 0;
    clamp(c);
    sx_widget_redraw(&c->base);
}

/* where a message's bubble begins, how wide it is (laid out: msg_height) */
static int bubble_x(Chat *c, const Msg *m, int *bw)
{
    SxApp *a = c->base.win->app;
    int p = pad(a), lh = sx_font_height(a->font);
    *bw = m->text_w + 2 * p < lh + 2 * p ? lh + 2 * p : m->text_w + 2 * p;
    return m->who == CHAT_YOU ? room_w(c) - p - *bw : p;
}

/* the message whose who-and-when line is at x, y in the widget, -1 none */
static int head_at(Chat *c, int x, int y)
{
    SxApp *a = c->base.win->app;
    int top = gap(a) - c->offset, p = pad(a);
    for (int i = 0; i < c->n; i++) {
        top += extra_before(c, i);
        Msg *m = &c->m[i];
        int h = full_height(c, m);
        if (y < top + h)
            return m->head && y >= top + p && y < top + p + think_height(c, m) && x >= 2 * p &&
                   x < 2 * p + m->think_hw ? i : -1;
        top += h + gap(a);
    }
    return -1;
}

/* the byte of a wrapped text at x, y (from its first line) */
static int lines_at(SxApp *a, XftFont *f, const char *t, const Lines *l, int x, int y)
{
    int i = y < 0 ? 0 : y / sx_font_height(f);
    if (y < 0 || !l->n || !t)
        return 0;
    if (i >= l->n)
        return l->start[l->n - 1] + l->count[l->n - 1];
    int k = l->start[i], end = k + l->count[i];
    for (int n; k < end; k = n) {
        n = utf8_next(t, k, end);
        int cw = sx_text_measure(a, f, t + k, n - k);
        if (x < (cw + 1) / 2)
            break;
        x -= cw;
    }
    return k;
}

/* the place in the words nearest to x, y in the widget */
static Place place_at(Chat *c, int x, int y)
{
    SxApp *a = c->base.win->app;
    int top = gap(a) - c->offset, p = pad(a);
    for (int i = 0; i < c->n; i++) {
        Msg *m = &c->m[i];
        top += extra_before(c, i);
        int h = msg_height(c, m), full = full_height(c, m), bw, bx = bubble_x(c, m, &bw);
        if (y < top)                    /* between two */
            return (Place) { i, 0, 0 };
        if (y >= top + full) {
            top += full + gap(a);
            continue;
        }
        if (m->who == CHAT_PICTURE)
            return (Place) { i, y >= top + h / 2, 0 };
        if (m->who == CHAT_MODEL) {
            int th = think_height(c, m), ty = y - top - p;
            if (ty < th)
                return (Place) { i, 0, m->think_open ? lines_at(a, a->font_small, m->think, &m->tl, x - bx - p,
                                                               ty - think_line_h(a) - sx_pt(a, 1.5)) : 0 };
            return (Place) { i, 1, md_at(a, &c->md_fonts, &m->md, x - bx - p, ty - th) };
        }
        if (is_note(m))
            return (Place) { i, 1, lines_at(a, a->font_small, m->text, &m->ln, x - p, y - top) };
        int pw, ph = 0;
        if (m->pic) {
            your_picture_size(c, m, &pw, &ph);
            ph += sx_pt(a, 4.5);
        }
        return (Place) { i, 1, lines_at(a, a->font, m->text, &m->ln, x - bx - p, y - top - p - ph) };
    }
    return (Place) { c->n, 0, 0 };
}

/* the words marked, as they're seen; an empty line between two messages */
static char *marked_text(SxWidget *w)
{
    Chat *c = (Chat *) w;
    char *out = NULL;
    size_t n = 0;
    int any = 0, from, to;
    FILE *f = has_sel(c) ? open_memstream(&out, &n) : NULL;
    if (!f)
        return NULL;
    for (int i = 0; i < c->n; i++)
        for (int part = 0; part < 2; part++) {
            Msg *m = &c->m[i];
            if (m->who == CHAT_PICTURE || !sel_in(c, i, part, &from, &to))
                continue;
            msg_height(c, m);           /* (laid out as it is now; the places with it) */
            sel_in(c, i, part, &from, &to);
            const char *t = part ? m->text : m->think;
            char *some = NULL;
            if (part && m->who == CHAT_MODEL) {
                some = md_copy(&m->md, from, to);
            } else if (t && (part || m->think_open)) {
                int len = (int) strlen(t);
                to = to > len ? len : to;
                some = from < to ? strndup(t + from, (size_t) (to - from)) : NULL;
            }
            if (some && *some) {
                fprintf(f, "%s%s", any ? "\n\n" : "", some);
                any = 1;
            }
            free(some);
        }
    fclose(f);
    if (any)
        return out;
    free(out);
    return NULL;
}

int chat_copy_marked(SxWidget *w)
{
    char *t = marked_text(w);
    if (t)
        sx_clip_set(w->win->app, t, 0);
    free(t);
    return t != NULL;
}

/* a double click: the word there (letters and digits; ' within it) */
static int word_byte(const char *t, int i, int len)
{
    unsigned char ch = (unsigned char) t[i];
    if (ch == '\'')
        return i > 0 && i + 1 < len && isalnum((unsigned char) t[i - 1]) && isalnum((unsigned char) t[i + 1]);
    while (i > 0 && ((unsigned char) t[i] & 0xC0) == 0x80)
        i--;
    if ((unsigned char) t[i] == 0xC2 || ((unsigned char) t[i] == 0xE2 && i + 1 < len && (unsigned char) t[i + 1] <= 0x81))
        return 0;                       /* « » “ ” … – and the like */
    return isalnum(ch) || ch == '_' || ch >= 0x80;
}

static void mark_word(Chat *c, Place p)
{
    if (p.m >= c->n)
        return;
    const Msg *m = &c->m[p.m];
    const char *t = !p.part ? m->think : m->who == CHAT_MODEL ? m->md.shown : m->text;
    int len = t ? (int) strlen(t) : 0, b = p.at, e = p.at;
    if (p.at > len || m->who == CHAT_PICTURE || (!p.part && !m->think_open))
        return;
    while (b > 0 && word_byte(t, b - 1, len))
        b--;
    while (e < len && word_byte(t, e, len))
        e++;
    c->sel_a = c->sel_b = p;
    c->sel_a.at = b, c->sel_b.at = e;
}

/* while the mouse is held past the edge: the chat comes along */
static void sel_scroll(SxApp *app, void *data)
{
    Chat *c = data;
    c->sel_timer = 0;
    int past = c->sel_y < 0 ? c->sel_y : c->sel_y >= c->base.h ? c->sel_y - c->base.h + 1 : 0;
    if (!c->selecting || !past)
        return;
    int step = sx_pt(app, 4.5) + abs(past) / 3, most = sx_font_height(app->font) * 4;
    c->offset += (past < 0 ? -1 : 1) * (step > most ? most : step);
    clamp(c);
    c->sel_b = place_at(c, c->sel_x, c->sel_y < 0 ? 0 : c->base.h - 1);
    c->sel_timer = sx_after(app, 40, sel_scroll, c);
    sx_widget_redraw(&c->base);
}

/* the marked part of a wrapped text's line, under its words */
static void line_marked(SxCanvas *cv, SxApp *a, XftFont *f, const char *t, int start, int count, int from, int to, int x, int y,
                        const XftColor *col)
{
    int b = from > start ? from : start, e = to < start + count ? to : start + count;
    if (b >= e)
        return;
    int bx = sx_text_measure(a, f, t + start, b - start);
    sx_fill(cv, col, x + bx, y, sx_text_measure(a, f, t + start, e - start) - bx, sx_font_height(f));
}

/* ---- drawing ---- */
/* under message i (its bottom at y) its icons, from x, yours up to x: clear while the mouse is on the message,
 * quiet otherwise */
/* can this one be clicked now? the one at work always (it stops the waiting) */
static int work_can(const Chat *c, const Msg *m, int act)
{
    if (c->busy)
        return c->busy == m->id && c->busy_act == act;
    return act == CHAT_A_WRITE || c->can_check;
}

static void acts_paint(Chat *c, SxCanvas *cv, int i, int y, int x)
{
    Msg *m = &c->m[i];
    SxApp *a = c->base.win->app;
    const SxTheme *t = &a->theme;
    int acts[CHAT_N_ACTIONS], na = acts_of(c, m, acts), as = act_size(a), isz = sx_pt(a, 15);
    static const char *const NAMES[] = { "edit-copy", "document-edit", "edit-delete", "view-refresh",
                                         "rating-up", "rating-down", "starred", "audio-volume-high",
                                         "media-playback-start", "document-edit", "view-reveal" };
    int ax = m->who == CHAT_YOU ? x - na * as : x, lit = c->base.hover && i == c->hover_msg;
    if (!na)
        return;
    char which[40];
    int at = 0, n = 0, vw = answers_w(c, i, which, sizeof which, &at, &n);
    if (vw) {               /* the one before, which it is, the one after */
        int iy = y + sx_pt(a, 2.25), ih = as - sx_pt(a, 3), ty2 = iy + (ih - sx_font_height(a->font_small)) / 2;
        const XftColor *on = lit ? &t->fg : &t->dim;
        int aw = sx_text_width(a, a->font_small, "◀");
        sx_text(cv, a->font_small, at > 0 ? on : &t->border, ax + (as - aw) / 2, ty2, "◀");
        sx_text(cv, a->font_small, on, ax + as, ty2, which);
        sx_text(cv, a->font_small, at < n - 1 ? on : &t->border, ax + vw - as + (as - aw) / 2, ty2, "▶");
        ax += vw;
    }
    for (int k = 0; k < na; k++) {
        int act = acts[k];
        if (!c->act_icon[act])
            c->act_icon[act] = sx_icon_load(a, NAMES[act], isz);
        int ix = ax + k * as, iy = y + sx_pt(a, 2.25);
        int work = act == CHAT_A_WRITE || act == CHAT_A_CHECK, now = work && c->busy == m->id && c->busy_act == act;
        if (now || m->marks & (1 << act)) {    /* done: 👍 👎 ★ stay marked */
            XftColor soft;
            sx_color_mix(a, &t->bg, &t->accent, 35, &soft);
            sx_rrect(cv, &soft, ix + sx_pt(a, 1.5), iy, as - sx_pt(a, 3), as - sx_pt(a, 3), sx_pt(a, 4.5));
            XftColorFree(a->dpy, a->visual, a->cmap, &soft);
        }
        if (c->act_icon[act])
            sx_image_draw_faded(cv, c->act_icon[act], ix + (as - isz) / 2, iy + (as - sx_pt(a, 3) - isz) / 2,
                                isz, isz, work ? now || work_can(c, m, act) ? 100 : 20 : lit || (m->marks & (1 << act)) ? 100 : 30);
    }
}

static void chat_paint(SxWidget *w, SxCanvas *cv)
{
    Chat *c = (Chat *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    c->head_top = c->link_top = -100000;   /* the box's spots: only where it's drawn this time */
    sx_canvas_clip(cv, w->x, w->y, w->w, w->h);
    sx_fill(cv, &t->bg, w->x, w->y, w->w, w->h);
    if (!c->n && c->empty) {
        int tw = sx_text_width(a, a->font, c->empty);
        sx_text(cv, a->font, &t->dim, w->x + (w->w - tw) / 2, w->y + w->h / 2 - sx_font_height(a->font) / 2, c->empty);
    }
    clamp(c);
    int y = w->y + gap(a) - c->offset, p = pad(a), r = sx_line_px(a, t->radius > 0 ? t->radius : 6);
    for (int i = 0; i < c->n; i++) {
        Msg *m = &c->m[i];
        if (i == 0 && c->sofar) {
            sofar_paint(c, cv, y);
            y += sofar_height(c) + gap(a);
        }
        if (c->sofar && i == divider_at(c)) {
            divider_paint(c, cv, y);
            y += divider_h(a) + gap(a);
        }
        int h = msg_height(c, m);
        if (y + h >= w->y && y < w->y + w->h) {
            XftFont *f = is_note(m) ? a->font_small : a->font;
            int lh = sx_font_height(f), from, to, tfrom, tto;
            int sel = sel_in(c, i, 1, &from, &to), tsel = sel_in(c, i, 0, &tfrom, &tto);
            XftColor mark;
            if (sel || tsel)
                sx_color_mix(a, is_note(m) ? &t->bg : m->who == CHAT_YOU ? &t->accent : &t->surface,
                             m->who == CHAT_YOU ? &t->accent_text : &t->accent, m->who == CHAT_YOU ? 30 : 40, &mark);
            if (m->who == CHAT_PICTURE) {
                int pw, ph;
                picture_size(c, m, &pw, &ph);
                if (m->im) {
                    sx_image_draw(cv, m->im, w->x + p, y, pw, ph);
                    /* its corner: the icon that opens how it was made (to make it again) */
                    int ib = icon_box(c), ix = w->x + p + pw - ib - sx_pt(a, 4.5), iy = y + sx_pt(a, 4.5);
                    if (!looked_at(m))
                        sx_rrect(cv, &t->surface, ix, iy, ib, ib, sx_pt(a, 4.5));
                    if (!c->edit_icon)
                        c->edit_icon = sx_icon_load(a, c->picture_icon ? c->picture_icon : "document-edit", sx_pt(a, 18));
                    if (c->edit_icon && !looked_at(m))
                        sx_image_draw(cv, c->edit_icon, ix + (ib - sx_pt(a, 18)) / 2, iy + (ib - sx_pt(a, 18)) / 2,
                                      sx_pt(a, 18), sx_pt(a, 18));
                } else
                    sx_text(cv, a->font_small, &t->dim, w->x + p, y, _("(a picture that isn't there any more)"));
                acts_paint(c, cv, i, y + h, w->x + p);
            } else if (is_note(m)) {
                for (int l = 0; l < m->ln.n; l++) {
                    if (sel)
                        line_marked(cv, a, f, m->text, m->ln.start[l], m->ln.count[l], from, to, w->x + p, y + l * lh, &mark);
                    sx_text_draw(cv, f, m->who == CHAT_NOTE ? &t->danger : &t->dim, w->x + p, y + l * lh,
                                 m->text + m->ln.start[l], m->ln.count[l]);
                }
            } else {
                int you = m->who == CHAT_YOU, bw = m->text_w + 2 * p;
                if (bw < lh + 2 * p)
                    bw = lh + 2 * p;
                int bx = you ? w->x + room_w(c) - p - bw : w->x + p;
                XftColor name = t->fg;
                if (m->head) {              /* a hint of the shade; the name in it, readable on that */
                    char hex[8], back[8], ink[8];
                    unsigned rgb = 0;
                    sx_tag_colour(a, m->shade, hex);
                    sscanf(hex + 1, "%x", &rgb);
                    XftColor shade = sx_color_rgb(a, rgb), soft;
                    sx_color_mix(a, &t->bg, &shade, 16, &soft);
                    sx_rrect(cv, &soft, bx, y, bw, h, r);
                    sx_color_hex(&soft, back);
                    if (!sx_color_stand_out(hex, back, 4.5, ink))
                        snprintf(ink, sizeof ink, "%s", hex);
                    sscanf(ink + 1, "%x", &rgb);
                    name = sx_color_rgb(a, rgb);
                    XftColorFree(a->dpy, a->visual, a->cmap, &soft);
                } else
                    sx_rrect(cv, you ? &t->accent : &t->surface, bx, y, bw, h, r);
                const XftColor *col = you ? &t->accent_text : m->waits ? &t->dim : &t->fg;
                if (!m->len && !m->think_len && !m->pic)         /* an answer that hasn't begun */
                    sx_text(cv, f, &t->dim, bx + p, y + p, "…");
                int th = m->who == CHAT_MODEL ? think_height(c, m) : 0;
                if (m->head) {
                    int fw = face_w(a, m), d = chat_face_size(a), ty = y + p + (fw ? (d - sx_font_height(a->font_bold)) / 2 : 0);
                    if (fw && m->face->im)
                        sx_image_draw(cv, m->face->im, bx + p, y + p, d, d);
                    else if (fw) {
                        int lw = sx_text_width(a, a->font_bold, m->face->letter);
                        sx_circle(cv, &name, bx + p + d / 2.0, y + p + d / 2.0, d / 2.0);
                        sx_text(cv, a->font_bold, &t->bg, bx + p + (d - lw) / 2, ty, m->face->letter);
                    }
                    int wx, wy;
                    const XftColor *ink = m->waits ? &t->dim : &name;
                    if (m->work)
                        work_place(c, m, &wx, &wy);
                    int most = m->work ? wx - p - fw - sx_pt(a, 3) : 0, cut = (int) strlen(m->head);
                    if (m->work && sx_text_width(a, a->font_bold, m->head) > most) {    /* a long name: "…" before the icons */
                        int dots = sx_text_width(a, a->font_bold, "…");
                        while (cut > 0 && sx_text_width_n(a, a->font_bold, m->head, cut) > most - dots)
                            for (cut--; cut > 0 && ((unsigned char) m->head[cut] & 0xc0) == 0x80;)
                                cut--;
                        sx_text(cv, a->font_bold, ink, bx + p + fw + sx_text_width_n(a, a->font_bold, m->head, cut), ty, "…");
                    }
                    sx_text_draw(cv, a->font_bold, ink, bx + p + fw, ty, m->head, cut);
                    if (m->waits)
                        sx_text(cv, a->font, &t->dim, bx + p + m->think_hw + sx_pt(a, 9), ty, m->waits);
                    if (w->hover && i == c->hot_head)
                        sx_fill(cv, &name, bx + p + fw, ty + sx_font_height(a->font_bold), m->think_hw - fw, sx_pt(a, 0.75));
                } else if (th) {            /* its thinking: the fold, dim */
                    char label[80];
                    think_label(m, label, sizeof label);
                    sx_text(cv, a->font_small, &t->dim, bx + p, y + p, label);
                    int sl = sx_font_height(a->font_small), ty = y + p + think_line_h(a) + sx_pt(a, 1.5);
                    for (int l = 0; tsel && m->think_open && l < m->tl.n; l++)
                        line_marked(cv, a, a->font_small, m->think, m->tl.start[l], m->tl.count[l], tfrom, tto, bx + p,
                                    ty + l * sl, &mark);
                    for (int l = 0; m->think_open && l < m->tl.n; l++)
                        sx_text_draw(cv, a->font_small, &t->dim, bx + p, ty + l * sl, m->think + m->tl.start[l],
                                     m->tl.count[l]);
                }
                if (m->who == CHAT_MODEL)
                    md_paint(cv, a, &c->md_fonts, &m->md, bx + p, y + p + th, bw - 2 * p, col, from,
                             sel ? to : 0, sel ? &mark : NULL);
                else
                {
                    int ty = y + p;
                    if (m->pic) {           /* yours with a picture: it first */
                        int pw, ph;
                        your_picture_size(c, m, &pw, &ph);
                        if (m->pim)
                            sx_image_draw(cv, m->pim, bx + bw - p - pw, ty, pw, ph);
                        else
                            sx_text(cv, a->font_small, &t->accent_text, bx + p, ty, _("(a picture that isn't there any more)"));
                        ty += ph + sx_pt(a, 4.5);
                    }
                    for (int l = 0; sel && m->len && l < m->ln.n; l++)
                        line_marked(cv, a, f, m->text, m->ln.start[l], m->ln.count[l], from, to, bx + p, ty + l * lh, &mark);
                    for (int l = 0; m->len && l < m->ln.n; l++)
                        sx_text_draw(cv, f, col, bx + p, ty + l * lh, m->text + m->ln.start[l], m->ln.count[l]);
                }
                if (m->work) {
                    int wx, wy;
                    work_place(c, m, &wx, &wy);
                    acts_paint(c, cv, i, y + wy, bx + wx);
                } else
                    acts_paint(c, cv, i, y + h, you ? bx + bw : bx);
            }
            if (sel || tsel)
                XftColorFree(a->dpy, a->visual, a->cmap, &mark);
        }
        y += full_height(c, m) + gap(a);
    }
    int by, bh;                     /* the bar, while there's more than fits */
    if (bar_box(c, &by, &bh)) {
        int wide = (c->bar_hot && w->hover) || c->bar_drag ? sx_pt(a, 6) : sx_pt(a, 3.75);
        sx_rrect(cv, c->bar_drag ? &t->fg : &t->dim, w->x + w->w - wide - sx_pt(a, 1.5), w->y + by, wide, bh, wide / 2);
    }
    sx_canvas_unclip(cv);
}

static int chat_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x;
    (void) y;
    Chat *c = (Chat *) w;
    int before = c->offset;
    c->stick = 0;
    c->offset += dir * sx_font_height(w->win->app->font) * 3;
    clamp(c);
    sx_widget_redraw(w);
    return c->offset != before;
}

/* ---- right click: Copy ---- */
static void copy_marked(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    chat_copy_marked(data);
}

static void copy_one(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->menu_msg >= 0 && c->menu_msg < c->n && c->m[c->menu_msg].text)
        sx_clip_set(c->base.win->app, c->m[c->menu_msg].text, 0);
}

static void copy_picture(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->menu_msg < 0 || c->menu_msg >= c->n || c->m[c->menu_msg].who != CHAT_PICTURE)
        return;
    char path[1400];
    picture_path(c, &c->m[c->menu_msg], path, sizeof path);
    sx_clip_set_image(c->base.win->app, path);
}

static void say_again(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->on_action && c->menu_msg >= 0 && c->menu_msg < c->n)
        c->on_action(&c->base, c->menu_msg, CHAT_A_SAY_AGAIN, c->action_data);
}

static void show_sound(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->on_action && c->menu_msg >= 0 && c->menu_msg < c->n)
        c->on_action(&c->base, c->menu_msg, CHAT_A_SHOW_SOUND, c->action_data);
}

static void copy_sound(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->on_action && c->menu_msg >= 0 && c->menu_msg < c->n)
        c->on_action(&c->base, c->menu_msg, CHAT_A_COPY_SOUND, c->action_data);
}

static void voice_text(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    if (c->on_action && c->menu_msg >= 0 && c->menu_msg < c->n)
        c->on_action(&c->base, c->menu_msg, CHAT_A_VOICE_TEXT, c->action_data);
}

static void remember_item(SxMenu *menu, int item, void *data)
{
    (void) menu;
    Chat *c = data;
    if (c->on_remember && c->menu_msg >= 0 && c->menu_msg < c->n)
        c->on_remember(&c->base, c->menu_msg, item - c->remember_first, c->remember_data);
}

static void copy_all(SxMenu *menu, int item, void *data)
{
    (void) menu;
    (void) item;
    Chat *c = data;
    size_t n = 1;
    for (int i = 0; i < c->n; i++)
        n += c->m[i].len + 2;
    char *all = malloc(n), *p = all;
    if (!all)
        return;
    for (int i = 0; i < c->n; i++) {
        if (c->m[i].who == CHAT_NOTE || c->m[i].who == CHAT_INFO || !c->m[i].len)
            continue;
        if (p != all) {
            memcpy(p, "\n\n", 2);
            p += 2;
        }
        memcpy(p, c->m[i].text, c->m[i].len);
        p += c->m[i].len;
    }
    *p = 0;
    sx_clip_set(c->base.win->app, all, 0);
    free(all);
}

static void menu_free(SxMenu *m, void *data)
{
    (void) data;
    sx_menu_free(m);
}

static void chat_press(SxWidget *w, int x, int y, int button)
{
    Chat *c = (Chat *) w;
    if (button == 1 && on_bar(c, x)) {      /* the bar: held, the chat follows the mouse */
        int by, bh;
        bar_box(c, &by, &bh);
        c->bar_drag = 1;
        c->bar_grab = y >= by && y < by + bh ? y - by : bh / 2;     /* beside it: its middle jumps there */
        bar_to(c, y - c->bar_grab);
        sx_widget_redraw(w);
        return;
    }
    if (button == 1)
        sel_none(c);
    if (button == 1 && c->n) {      /* a picture: open it in slynxview */
        SxApp *a = w->win->app;
        if (c->sofar && y >= c->head_top && y < c->head_top + sx_font_height(a->font_bold) &&
            x < w->w / 2) {             /* Story so far: open or fold it */
            c->sofar_open = !c->sofar_open;
            c->view = -1;
            c->sofar_room = -1;
            sx_widget_redraw(w);
            return;
        }
        if (c->sofar && c->link_top > -100000 && y >= c->link_top && y < c->link_top + sx_font_height(a->font_small)) {
            int to = x >= c->old_x0 && x < c->old_x1 ? (c->view < 0 ? c->nolder - 1 : c->view - 1)
                     : x >= c->new_x0 && x < c->new_x1 ? (c->view + 1 >= c->nolder ? -1 : c->view + 1) : -2;
            if (to != -2) {             /* ◀ older · newer ▶: another one to read */
                c->view = to;
                c->sofar_room = -1;
                sx_widget_redraw(w);
                return;
            }
        }
        if (c->sofar && c->on_action && c->link_top > -100000 && y >= c->link_top &&
            y < c->link_top + sx_font_height(a->font_small)) {
            if (x >= c->edit_x0 && x < c->edit_x1) {        /* So far: edit · drop */
                c->on_action(w, -1, CHAT_A_EDIT, c->action_data);
                return;
            }
            if (x >= c->drop_x0 && x < c->drop_x1) {
                c->on_action(w, -1, CHAT_A_DELETE, c->action_data);
                return;
            }
        }
        int top = gap(a) - c->offset;
        for (int i = 0; i < c->n; i++) {
            top += extra_before(c, i);
            int h = msg_height(c, &c->m[i]);
            int acts[CHAT_N_ACTIONS], na = acts_of(c, &c->m[i], acts), as = act_size(a);
            if (c->m[i].work && c->on_action) {
                int wx, wy;
                work_place(c, &c->m[i], &wx, &wy);
                int k = x >= pad(a) + wx ? (x - pad(a) - wx) / as : -1;
                if (y >= top + wy && y < top + wy + as && k >= 0 && k < na) {
                    if (work_can(c, &c->m[i], acts[k]))
                        c->on_action(w, i, acts[k], c->action_data);
                    return;
                }
            } else if (na && y >= top + h && y < top + h + as && c->on_action) {     /* an icon under it */
                Msg *m = &c->m[i];
                int p = pad(a), lh = sx_font_height(a->font), bw = m->text_w + 2 * p;
                if (bw < lh + 2 * p)
                    bw = lh + 2 * p;
                int you = m->who == CHAT_YOU, bx = you ? room_w(c) - p - bw : p, ax = you ? bx + bw - na * as : bx;
                int vw = answers_w(c, i, NULL, 0, NULL, NULL);
                if (vw && x >= ax && x < ax + vw) {     /* ◀ 2/3 ▶ */
                    if (x < ax + as || x >= ax + vw - as)
                        c->on_action(w, i, x < ax + as ? CHAT_A_ANSWER_BEFORE : CHAT_A_ANSWER_AFTER, c->action_data);
                    return;
                }
                ax += vw;
                int k = x >= ax ? (x - ax) / as : -1;
                if (k >= 0 && k < na) {
                    c->on_action(w, i, acts[k], c->action_data);
                    return;
                }
            }
            Msg *m = &c->m[i];
            if (m->head && c->on_head && head_at(c, x, y) == i) {
                c->on_head(w, i, c->head_data);
                return;
            }
            if (m->who == CHAT_MODEL && m->think_len && y >= top && y < top + pad(a) + think_line_h(a) &&
                x >= pad(a) && x < 2 * pad(a) + m->text_w) {    /* the thinking's fold: open / shut */
                m->think_open = !m->think_open;
                m->tl.wrap_w = -1;
                sx_widget_redraw(w);
                return;
            }
            if (y >= top && y < top + h && c->m[i].who == CHAT_YOU && c->m[i].pic && c->m[i].pim) {
                int pw, ph, p = pad(a);     /* your picture: open it in slynxview */
                your_picture_size(c, &c->m[i], &pw, &ph);
                if (y >= top + p && y < top + p + ph) {
                    char path[1400];
                    snprintf(path, sizeof path, "%s/%s", c->dir, c->m[i].pic);
                    char *argv[] = { "slynxview", path, NULL };
                    sx_spawn(argv, NULL);
                    return;
                }
            }
            if (y >= top && y < top + h && c->m[i].who == CHAT_PICTURE && c->m[i].im) {
                int pw, ph, ib = icon_box(c), p = pad(a);
                picture_size(c, &c->m[i], &pw, &ph);
                int ix = p + pw - ib - sx_pt(a, 4.5), iy = top + sx_pt(a, 4.5);
                if (!looked_at(&c->m[i]) && x >= ix && x < ix + ib && y >= iy && y < iy + ib) {     /* the icon: its window */
                    if (c->on_picture)
                        c->on_picture(w, c->m[i].text, c->picture_data);
                    return;
                }
                if (x >= p + pw)        /* beside it */
                    return;
                char path[1400];
                picture_path(c, &c->m[i], path, sizeof path);
                char *argv[] = { "slynxview", path, NULL };
                sx_spawn(argv, NULL);
                return;
            }
            top += full_height(c, &c->m[i]) + gap(a);
        }
        /* none of those: words are marked from here */
        int twice = w->win->last_click - c->click_at < 400 && abs(x - c->press_x) < sx_pt(a, 3.75) &&
                    abs(y - c->press_y) < sx_pt(a, 3.75);
        c->click_at = twice ? 0 : w->win->last_click;
        c->selecting = 1;
        c->sel_stuck = c->stick;
        c->press_x = c->sel_x = x, c->press_y = c->sel_y = y;
        c->sel_a = c->sel_b = place_at(c, x, y);
        if (twice)
            mark_word(c, c->sel_a);
        sx_widget_redraw(w);
        return;
    }
    if (button != 3 || !c->n)
        return;
    SxApp *a = w->win->app;
    int top = gap(a) - c->offset;
    c->menu_msg = -1;
    for (int i = 0; i < c->n; i++) {
        top += extra_before(c, i);
        int h = full_height(c, &c->m[i]);
        if (y >= top && y < top + h)
            c->menu_msg = i;
        top += h + gap(a);
    }
    SxMenu *m = sx_menu_new(a);
    if (has_sel(c)) {
        sx_menu_add(m, _("Copy"), copy_marked, c);
        sx_menu_add_separator(m);
    }
    if (c->menu_msg >= 0 && c->m[c->menu_msg].who == CHAT_PICTURE)
        sx_menu_add(m, _("Copy picture"), copy_picture, c);
    else
        sx_menu_add(m, _("Copy this message"), copy_one, c);
    if (c->menu_msg < 0)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Copy the whole chat"), copy_all, c);
    if (c->on_remember && c->menu_msg >= 0 &&
        (c->m[c->menu_msg].who == CHAT_YOU || c->m[c->menu_msg].who == CHAT_MODEL) && c->m[c->menu_msg].len) {
        c->remember_first = sx_menu_count(m);
        for (int k = 0; k < N_MEMORY; k++) {
            char label[120];
            snprintf(label, sizeof label, _("Remember: %s"), _(MEMORY_NAMES[k]));
            sx_menu_add(m, label, remember_item, c);
        }
        sx_menu_add(m, _("Add to this chat's story"), remember_item, c);   /* which: N_MEMORY */
    }
    if (c->listen && c->on_action && c->menu_msg >= 0 && c->m[c->menu_msg].who == CHAT_MODEL &&
        c->m[c->menu_msg].len) {
        sx_menu_add(m, _("Speak again"), say_again, c);
        sx_menu_add(m, _("Voice text…"), voice_text, c);
        if (c->m[c->menu_msg].sound) {
            sx_menu_add(m, _("Show its sound"), show_sound, c);
            sx_menu_add(m, _("Copy sound path"), copy_sound, c);
        }
    }
    if (c->on_context && c->menu_msg >= 0)
        c->on_context(w, c->menu_msg, m, c->context_data);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void chat_drag(SxWidget *w, int x, int y)
{
    Chat *c = (Chat *) w;
    if (c->bar_drag)
        bar_to(c, y - c->bar_grab);
    if (!c->selecting)
        return;
    int near = sx_pt(w->win->app, 2.25);
    if (c->sel_x == c->press_x && c->sel_y == c->press_y && abs(x - c->press_x) < near && abs(y - c->press_y) < near)
        return;                     /* only a shaky click */
    c->sel_x = x, c->sel_y = y;
    c->sel_b = place_at(c, x, y < 0 ? 0 : y >= w->h ? w->h - 1 : y);
    if ((y < 0 || y >= w->h) && !c->sel_timer)
        c->sel_timer = sx_after(w->win->app, 40, sel_scroll, c);
    sx_widget_redraw(w);
}

static void chat_release(SxWidget *w, int x, int y, int inside)
{
    (void) y;
    Chat *c = (Chat *) w;
    if (c->selecting) {
        c->selecting = 0;
        if (has_sel(c)) {
            sx_primary_claim(w, marked_text);
            if (w->on_change)
                w->on_change(w, w->data);
        } else if (c->sel_stuck) {
            c->stick = 1;           /* only a click: it goes on following the answer */
        }
        sx_widget_redraw(w);
    }
    if (c->bar_drag) {
        c->bar_drag = 0;
        c->bar_hot = inside && on_bar(c, x);
        sx_widget_redraw(w);
    }
}

static void chat_motion(SxWidget *w, int x, int y)
{
    Chat *c = (Chat *) w;
    if (on_bar(c, x) != c->bar_hot) {
        c->bar_hot = !c->bar_hot;
        sx_widget_redraw(w);
    }
    SxApp *a = w->win->app;
    int top = gap(a) - c->offset, at = -1;
    for (int i = 0; i < c->n && at < 0; i++) {
        top += extra_before(c, i);
        int h = full_height(c, &c->m[i]);
        if (y >= top && y < top + h)
            at = i;
        top += h + gap(a);
    }
    int head = c->on_head ? head_at(c, x, y) : -1;
    if (at != c->hover_msg || head != c->hot_head) {
        c->hover_msg = at;
        c->hot_head = head;
        sx_widget_redraw(w);
    }
}

static void chat_destroy(SxWidget *w)
{
    Chat *c = (Chat *) w;
    sx_primary_release(w);
    if (c->sel_timer)
        sx_after_cancel(w->win->app, c->sel_timer);
    if (c->edit_icon)
        sx_image_free(c->edit_icon);
    for (int k = 0; k < CHAT_N_ACTIONS; k++)
        if (c->act_icon[k])
            sx_image_free(c->act_icon[k]);
    chat_clear(w);
    free(c->m);
    free(c->empty);
    md_free(&c->sofar_md);
    md_fonts_free(w->win->app, &c->md_fonts);
}

static const SxClass CHAT = { .name = "chat", .paint = chat_paint, .scroll = chat_scroll, .press = chat_press,
                              .motion = chat_motion, .drag = chat_drag, .release = chat_release,
                              .destroy = chat_destroy, .swipe = 1 };

/* ---- the outside ---- */
SxWidget *chat_new(SxWindow *win, const char *empty)
{
    Chat *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->base.cls = &CHAT;
    c->base.visible = 1;
    c->stick = 1;
    c->hover_msg = c->hot_head = -1;
    c->view = -1;                       /* the story in use */
    c->link_top = c->head_top = -100000;
    c->empty = empty ? strdup(empty) : NULL;
    sx_window_add(win, &c->base);
    return &c->base;
}

static int put(Msg *m, const char *text, size_t n)
{
    if (m->len + n + 1 > m->cap) {
        size_t cap = m->cap ? m->cap : 256;
        while (cap < m->len + n + 1)
            cap *= 2;
        char *t = realloc(m->text, cap);
        if (!t)
            return 0;
        m->text = t;
        m->cap = cap;
    }
    memcpy(m->text + m->len, text, n);
    m->len += n;
    m->text[m->len] = 0;
    m->wrap_w = m->ln.wrap_w = -1;
    return 1;
}

int chat_add(SxWidget *w, int who, const char *text)
{
    Chat *c = (Chat *) w;
    if (c->n == c->cap) {
        Msg *t = realloc(c->m, sizeof *t * (size_t) (c->cap = c->cap ? c->cap * 2 : 16));
        if (!t)
            return -1;
        c->m = t;
    }
    static long ids;
    Msg *m = &c->m[c->n];
    memset(m, 0, sizeof *m);
    m->who = who;
    m->id = ++ids;
    m->wrap_w = m->ln.wrap_w = m->tl.wrap_w = -1;
    put(m, text ? text : "", text ? strlen(text) : 0);
    c->stick = 1;                   /* something new: show it */
    sx_widget_redraw(w);
    return c->n++;
}

int chat_add_from(SxWidget *w, const char *head, int shade, const char *text)
{
    int i = chat_add(w, CHAT_MODEL, text);
    if (i >= 0) {
        ((Chat *) w)->m[i].head = strdup(head);
        ((Chat *) w)->m[i].shade = shade;
    }
    return i;
}

void chat_waits(SxWidget *w, int i, const char *hint)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    c->m[i].waits = hint;
    sx_widget_redraw(w);
}

void chat_set_face(SxWidget *w, int i, const ChatFace *face)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    c->m[i].face = face;
    sx_widget_redraw(w);
}

void chat_on_head(SxWidget *w, void (*cb)(SxWidget *w, int i, void *data), void *data)
{
    ((Chat *) w)->on_head = cb;
    ((Chat *) w)->head_data = data;
}

void chat_picture_icon(SxWidget *w, const char *icon) { ((Chat *) w)->picture_icon = icon; }

void chat_on_context(SxWidget *w, void (*cb)(SxWidget *w, int i, SxMenu *menu, void *data), void *data)
{
    ((Chat *) w)->on_context = cb;
    ((Chat *) w)->context_data = data;
}

void chat_append(SxWidget *w, int i, const char *text)
{
    Chat *c = (Chat *) w;
    if (i >= 0 && i < c->n && text) {
        Msg *m = &c->m[i];
        if (!m->len && *text && m->think_open) {    /* the answer begins: its thinking folds */
            m->think_open = 0;
            m->tl.wrap_w = -1;
        }
        put(m, text, strlen(text));
        sx_widget_redraw(w);
    }
}

static void think_put(Msg *m, const char *text, size_t n)
{
    if (m->think_len + n + 1 > m->think_cap) {
        size_t cap = m->think_cap ? m->think_cap : 256;
        while (cap < m->think_len + n + 1)
            cap *= 2;
        char *t = realloc(m->think, cap);
        if (!t)
            return;
        m->think = t;
        m->think_cap = cap;
    }
    memcpy(m->think + m->think_len, text, n);
    m->think_len += n;
    m->think[m->think_len] = 0;
    m->tl.wrap_w = -1;
}

void chat_think_add(SxWidget *w, int i, const char *words)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n || !words || !*words)
        return;
    Msg *m = &c->m[i];
    if (!m->len && !m->think_len)   /* it begins to think: the fold opens */
        m->think_open = 1;
    think_put(m, words, strlen(words));
    sx_widget_redraw(w);
}

void chat_think_set(SxWidget *w, int i, const char *words)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    c->m[i].think_len = 0;
    c->m[i].think_open = 0;
    if (words && *words)
        think_put(&c->m[i], words, strlen(words));
    else if (c->m[i].think)
        c->m[i].think[0] = 0;
    sx_widget_redraw(w);
}

void chat_made_set(SxWidget *w, int i, const char *json)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    free(c->m[i].made);
    c->m[i].made = json && *json ? strdup(json) : NULL;
}

const char *chat_made(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    return i >= 0 && i < c->n && c->m[i].made ? c->m[i].made : "";
}

void chat_set_picture(SxWidget *w, int i, const char *name)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    Msg *m = &c->m[i];
    free(m->pic);
    if (m->pim)
        sx_image_free(m->pim);
    m->pim = NULL;
    m->pic = name && *name ? strdup(name) : NULL;
    m->wrap_w = m->ln.wrap_w = -1;
    sx_widget_redraw(w);
}

const char *chat_picture(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    return i >= 0 && i < c->n ? c->m[i].pic : NULL;
}

const char *chat_think(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    return i >= 0 && i < c->n && c->m[i].think_len ? c->m[i].think : "";
}

void chat_set(SxWidget *w, int i, const char *text)
{
    Chat *c = (Chat *) w;
    if (i >= 0 && i < c->n) {
        if (c->m[i].who != CHAT_MODEL && (c->sel_a.m == i || c->sel_b.m == i))
            sel_none(c);
        c->m[i].len = 0;
        put(&c->m[i], text ? text : "", text ? strlen(text) : 0);
        sx_widget_redraw(w);
    }
}

void chat_remove(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    if (c->sel_a.m >= i || c->sel_b.m >= i)     /* it, or after it */
        sel_none(c);
    free(c->m[i].text);
    free(c->m[i].think);
    free(c->m[i].head);
    free(c->m[i].pic);
    free(c->m[i].made);
    free(c->m[i].answers);
    if (c->m[i].pim)
        sx_image_free(c->m[i].pim);
    lines_free(&c->m[i].ln);
    lines_free(&c->m[i].tl);
    md_free(&c->m[i].md);
    if (c->m[i].im)
        sx_image_free(c->m[i].im);
    memmove(&c->m[i], &c->m[i + 1], sizeof *c->m * (size_t) (c->n - i - 1));
    c->n--;
    sx_widget_redraw(w);
}


void chat_copy_only(SxWidget *w)
{
    ((Chat *) w)->copy_only = 1;
}

void chat_work(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    if (i >= 0 && i < c->n)
        c->m[i].work = 1;
    sx_widget_redraw(w);
}

void chat_work_state(SxWidget *w, int can_check, long busy, int action)
{
    Chat *c = (Chat *) w;
    if (c->can_check == can_check && c->busy == busy && c->busy_act == action)
        return;
    c->can_check = can_check, c->busy = busy, c->busy_act = action;
    sx_widget_redraw(w);
}

void chat_on_action(SxWidget *w, void (*cb)(SxWidget *w, int i, int action, void *data), void *data)
{
    ((Chat *) w)->on_action = cb;
    ((Chat *) w)->action_data = data;
}

void chat_set_sound(SxWidget *w, int i, int has)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n || c->m[i].sound == (has != 0))
        return;
    c->m[i].sound = has != 0;
    sx_widget_redraw(w);
}

void chat_mark(SxWidget *w, int i, int action)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    if (action == CHAT_A_UP || action == CHAT_A_DOWN)   /* one of the two */
        c->m[i].marks &= ~(1 << CHAT_A_UP | 1 << CHAT_A_DOWN);
    c->m[i].marks |= 1 << action;
    sx_widget_redraw(w);
}

void chat_on_remember(SxWidget *w, void (*cb)(SxWidget *w, int i, int which, void *data), void *data)
{
    ((Chat *) w)->on_remember = cb;
    ((Chat *) w)->remember_data = data;
}

void chat_listen(SxWidget *w, int on)
{
    Chat *c = (Chat *) w;
    c->listen = on;
    sx_widget_redraw(w);
}

void chat_hide_tags(SxWidget *w, int on)
{
    Chat *c = (Chat *) w;
    if (c->hide_tags == !!on)
        return;
    c->hide_tags = !!on;
    for (int i = 0; i < c->n; i++)
        c->m[i].wrap_w = -1;            /* laid out again, with or without them */
    sx_widget_redraw(w);
}

void chat_unmark(SxWidget *w, int i, int action)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    c->m[i].marks &= ~(1 << action);
    sx_widget_redraw(w);
}

void chat_on_picture(SxWidget *w, void (*cb)(SxWidget *w, const char *picture, void *data), void *data)
{
    ((Chat *) w)->on_picture = cb;
    ((Chat *) w)->picture_data = data;
}

void chat_set_dir(SxWidget *w, const char *dir)
{
    snprintf(((Chat *) w)->dir, sizeof ((Chat *) w)->dir, "%s", dir ? dir : "");
}

void chat_mode_set(SxWidget *w, const char *mode)
{
    snprintf(((Chat *) w)->mode, MODE_NAME, "%s", mode ? mode : "");
}

const char *chat_mode(SxWidget *w) { return ((Chat *) w)->mode; }

void chat_answers_set(SxWidget *w, int i, const char *json)
{
    Chat *c = (Chat *) w;
    if (i >= c->n)
        return;
    char **to = i < 0 ? &c->answers : &c->m[i].answers;
    char *now = json && *json ? strdup(json) : NULL;
    free(*to);
    *to = now;
    SxJson *a = now ? sx_json_parse(now, (size_t) -1, NULL) : NULL;
    int others = (int) sx_json_len(sx_json_get(a, "others")), at = (int) sx_json_int(sx_json_get(a, "shown"), others);
    sx_json_free(a);
    at = at < 0 ? 0 : at > others ? others : at;
    *(i < 0 ? &c->ans_n : &c->m[i].ans_n) = others ? others + 1 : 0;
    *(i < 0 ? &c->ans_at : &c->m[i].ans_at) = at;
    sx_widget_redraw(w);
}

const char *chat_answers(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    const char *t = i < 0 ? c->answers : i < c->n ? c->m[i].answers : NULL;
    return t ? t : "";
}

int chat_question(SxWidget *w, int i)
{
    return question_of((Chat *) w, i);
}

void chat_clear(SxWidget *w)
{
    Chat *c = (Chat *) w;
    *c->mode = 0;
    while (c->n)
        chat_remove(w, c->n - 1);
    chat_answers_set(w, -1, NULL);
    chat_summary_set(w, NULL, 0, NULL, 0);
    chat_story_older(w, NULL, 0);
    c->sofar = 0;
    c->sofar_open = 0;
    c->offset = 0;
    c->stick = 1;
}

int chat_count(SxWidget *w) { return ((Chat *) w)->n; }
long chat_id(SxWidget *w, int i) { Chat *c = (Chat *) w; return i >= 0 && i < c->n ? c->m[i].id : 0; }
int chat_find(SxWidget *w, long id)
{
    Chat *c = (Chat *) w;
    for (int i = 0; id && i < c->n; i++)
        if (c->m[i].id == id)
            return i;
    return -1;
}
int chat_who(SxWidget *w, int i) { Chat *c = (Chat *) w; return i >= 0 && i < c->n ? c->m[i].who : -1; }

const char *chat_text(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    return i >= 0 && i < c->n && c->m[i].text ? c->m[i].text : "";
}

void chat_summary_set(SxWidget *w, const char *text, int covered, const char *digest, int edited)
{
    Chat *c = (Chat *) w;
    free(c->sum);
    c->sum = text && *text ? strdup(text) : NULL;
    c->sum_covered = c->sum ? covered : 0;
    snprintf(c->sum_digest, sizeof c->sum_digest, "%s", c->sum && digest ? digest : "");
    c->sum_edited = c->sum ? edited : 0;
    c->sofar_room = -1;
    sx_widget_redraw(w);
}

const char *chat_summary(SxWidget *w, int *covered, const char **digest, int *edited)
{
    Chat *c = (Chat *) w;
    if (covered)
        *covered = c->sum_covered;
    if (digest)
        *digest = c->sum_digest;
    if (edited)
        *edited = c->sum_edited;
    return c->sum;
}

void chat_story_older(SxWidget *w, const char *const *texts, int n)
{
    Chat *c = (Chat *) w;
    for (int i = 0; i < c->nolder; i++)
        free(c->older[i]);
    free(c->older);
    c->older = NULL;
    c->nolder = 0;
    c->view = -1;
    if (n > 0 && (c->older = calloc((size_t) n, sizeof *c->older)))
        for (int i = 0; i < n; i++)
            if ((c->older[c->nolder] = strdup(texts[i] ? texts[i] : "")))
                c->nolder++;
    c->sofar_room = -1;
    sx_widget_redraw(w);
}

void chat_sofar(SxWidget *w, int shown, const char *name)
{
    Chat *c = (Chat *) w;
    shown = shown && c->sum;
    if (shown == c->sofar && !strcmp(c->sofar_name, name ? name : ""))
        return;
    c->sofar = shown;
    snprintf(c->sofar_name, sizeof c->sofar_name, "%s", name ? name : "");
    c->sofar_room = -1;
    sx_widget_redraw(w);
}

int chat_offset(SxWidget *w) { return ((Chat *) w)->offset; }

void chat_offset_set(SxWidget *w, int offset)
{
    Chat *c = (Chat *) w;
    c->stick = 0;
    c->offset = offset;
    sx_widget_redraw(w);
}

int chat_at_end(SxWidget *w)
{
    return ((Chat *) w)->stick;
}

void chat_show(SxWidget *w, int i)
{
    Chat *c = (Chat *) w;
    if (i < 0 || i >= c->n)
        return;
    int top = 0;
    for (int k = 0; k <= i; k++)
        top += extra_before(c, k) + (k < i ? full_height(c, &c->m[k]) + gap(w->win->app) : 0);
    c->offset = top;
    c->stick = 0;
    clamp(c);
    sx_widget_redraw(w);
}

void chat_stay(SxWidget *w)
{
    ((Chat *) w)->stick = 0;
}

void chat_to_end(SxWidget *w)
{
    ((Chat *) w)->stick = 1;
    sx_widget_redraw(w);
}
