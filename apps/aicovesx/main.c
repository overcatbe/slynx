/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AIcoveSX: slynx's AI app. Personas on the left, the chat with the chosen one on the right, its
 * answer word by word as the model writes it. Over the chat: slynxsys's models in a dropdown and
 * Start / Stop. They start exactly as slynxsys starts them (its llama.c is built in: the same model
 * files, folder, GPU layers, context and options); the persona's own settings (persona.c) go with
 * every message and win over the model's wherever llama-server takes them per message. Nothing
 * starts by itself. Each persona keeps its chat while the window is open; every chat is saved as it goes
 * (history.c).
 *
 *   Enter sends (not while an answer comes), Shift+Enter a new line, Escape stops an answer. Right-click the chat: Copy. */
#define _GNU_SOURCE
#include "buf.h"
#include "chat.h"
#include "editor.h"
#include "face.h"
#include "history.h"
#include "jobs.h"
#include "jobwin.h"
#include "aitools.h"
#include "picwin.h"
#include "plist.h"
#include "log.h"
#include "persona.h"
#include "stream.h"
#include "voice.h"
#include "voicewin.h"
#include "voices.h"
#include "listen.h"
#include "longchat.h"
#include "knowledge.h"
#include "persona-settings.h"
#include "knowwin.h"
#include "files.h"
#include "machines.h"
#include "mailtool.h"
#include "newstool.h"
#include "writewin.h"
#include "never.h"
#include "app.h"
#include "md.h"
#include "share.h"
#include "../slynxsys/llama.h"
#include "../slynxsys/remote.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/sys.h"
#include <stdint.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

static struct {
    SxApp *app;
    SxWindow *win;
    Persona *p;
    int np, cur;
    const char **names;
    SxWidget *list, *title, *model, *input, *send, *fresh, *add;
    SxWidget *imp, *exp;            /* Import… and Export… under + New: a persona as one zip (share.c) */
    SxWidget *data;                 /* the open chat's folder in millerSX (once it has one), beside its title */
    SxWidget *del;                  /* the open chat into the trash (once it has a file) */
    SxWidget *chat_title;           /* the chat's own name, next to the persona's: Enter keeps it */
    SxWidget *portrait;             /* the persona's face at the top right, its ring while it works */
    SxWidget *log;                  /* the strip at the bottom: what's happening */
    SxWidget *menu;                 /* the person button: the persona bar open / closed */
    SxWidget *hist;                 /* the list button: the chosen persona's saved chats */
    SxWidget *edit;                 /* ✎: the chosen persona's window */
    SxWidget *settings;             /* ⚙: slynxsys → AI → Chat */
    SxWidget *stopall;              /* Stop all: the model and the helpers marked for it */
    SxWidget *mic;                  /* 🎤 beside Send: hold to talk (listen.c) */
    int mic_on;                     /* held: recording */
    SxWidget *agent;                /* the agent: every persona's jobs */
    SxWidget *writing;              /* ✎: the Writing window */
    SxWidget *access;               /* shared File access… dialog (~/AIcoveSX/access.txt) */
    SxWidget *never;                /* ⛔: the words no persona may use */
    SxWidget *clock;                /* the clock: the chosen persona's jobs */
    int chosen;                     /* a persona has been chosen (at the start: nobody) */
    char (*files)[CHAT_FILE];       /* each persona's chat: its file in chats/ ("" not saved yet) */
    int *tools;                     /* each persona's chat: the tools it may use (TOOL_*) */
    SxWidget *tool_btn[5];          /* Web/links, Pictures, Voice, Thinking, slynxnews: lit when on (for the chat shown) */
    SxWidget *len_drop, *style_drop;    /* the chat's length and style ("Length", "Style": as set) */
    SxWidget *mode_drop;                /* its mode ("Mode": none); there only when the persona has modes */
    char mode_names[MODES_MAX][MODE_NAME];
    int n_modes;
    /* where Pictures and Voice are made: here, or one of your other machines (Settings → Machines);
     * shown beside their switch only when there's a choice */
    SxWidget *from_drop[2];
    char from_host[2][9][64];       /* [0] "here", then the machines that have one */
    const char *from_names[2][9];
    char from_label[2][9][80];
    int from_n[2];
    int bar;                        /* the persona bar is open */
    int badge_timer;                /* watching for you to scroll down to the answer, 0 none */
    SxWidget **chats;               /* one per persona, only the chosen one shown */
    Stream *stream;                 /* the answer coming now (one at a time) */
    int stream_of, answer;          /* whose chat it goes into, and which message */
    char stream_id[128];            /* that persona's id (the list can change while it answers) */
    char running[300];              /* the model that answers (llama-server's id, "" none) */
    int thinking;
    int think_gap;                  /* a new round after tools: its thinking apart from the last */
    int stopped;                    /* you stopped the answer: no picture, no voice for it */
    int bring_back;                 /* the chat model ran here as the answer began: back after its picture
                                     * and voice if they made it step aside (gpufit.c) */
    int text_gap;                   /* a new round after tools: its words a paragraph of their own */
    size_t round_from;              /* where this round's words start in the answer (a round's own words
                                     * go back with its tool calls, never the earlier rounds' again) */
    /* the chat's switches, yes or no for each message: a Picture made after the answer, then the Voice
     * (by AIcoveSX itself, never left to the model to decide); Web/links: the links in your message
     * opened first, then the model searches and opens pages as it likes (one that can't call tools
     * gets a search of your message when there's no link in it) */
    char *web_ctx;                  /* what was read before this answer, added to your message; NULL none */
    SxJson *web_log;                /* this answer's searches and pages, with what came (its "made") */
    int web_for;                    /* whose answer they are for, -1 none */
    char web_links[8][2000];        /* your message's links, opened one after the other */
    int web_n, web_i;
    int no_calls;                   /* the running model can't call tools (/props, or its server said so) */
    Stream *pic_stream;             /* the picture's description being written, NULL none */
    char *pic_text;                 /* its call of make_picture */
    char *pic_desc;                 /* the description sent to be painted (the picture's "made") */
    int pic_me;
    int pic_of, pic_answer;         /* whose answer it's for */
    int pic_stopped;                /* you pressed Stop while it was asked for */
    /* a long chat (longchat.c, as AIcove): its summary kept up before an answer, the meter */
    int keeping;                    /* the older messages being summarised before an answer */
    char saying[200];               /* what it says meanwhile ("" nothing) */
    SxWidget *meter, *summarise;    /* how full the context is; Summarise now */
    char measured_for[400];         /* what the meter shows was measured for ("" again) */
    int measuring;
    char write_note[600];           /* the write being asked about, for the chat's line */
    int n_ctx;                      /* the running model's context (/props; 0 unknown: 8192 is assumed) */
    int look_up;                    /* the last prompt made: its knowledge is looked up (the tools go along) */
    SxWidget *know;                 /* the persona's knowledge: its folder */
    char attach[1100], attach_name[200];    /* a picture to go with the next message ("" none) */
    SxWidget *clip, *attach_lbl;    /* 📎; the line saying which (a click removes it) */
    int choosing;
    /* the models: slynxsys's, in the dropdown; Start / Stop */
    Launcher l[64];
    int nl;
    RemoteItem r[REMOTE_MAX];       /* other machines' models (as they last said), after ours */
    int nr;
    char lnames[64 + REMOTE_MAX][220];
    SxWidget *mdrop, *mbutton;
    int head_y;                     /* where the line between the persona's rows and the chat is */
    time_t refused;                 /* when a model couldn't be started: typing doesn't ask again at once */
    int model_says;                 /* there's something beside them: what runs, what it does */
    int starting;                   /* the one being started (-1 none) */
    int start_next;                 /* start this one once the old one is gone (-1 none) */
    int ticks, timer;               /* the waiting: how long so far, its timer (0 none) */
    int pending;                    /* Send was pressed while the model started: it goes when it runs */
    SxWidget *again_in;             /* pending is Answer again: in this chat, for message again_id; NULL it's Send */
    long again_id;
    int answer_model;               /* the model that ran when the answer began (-1 none known) */
    int resume;                     /* a helper (pictures) stopped it: the answer goes on when it runs again */
    SxWidget *grip;                 /* the message field's top edge: dragged, it's as tall as you like */
    SxWidget *log_grip;             /* the strip's top edge: dragged, more or fewer rows */
    int input_h;                    /* the height you dragged it to (0: as its text needs) */
    /* tools during one answer: what the model asked for, what it got, rounds so far */
    char *calls;                    /* the last stream's tool calls (JSON), NULL none */
    SxJson *extra;                  /* this answer's tool messages (sent after the chat), NULL none */
    SxJson *queue;                  /* the calls still to do */
    int qi, rounds, tooling, cancel;
    char *tool_sum;                 /* this answer's older tool rounds, summed up (NULL none) */
    int no_tools;                   /* the context is nearly full: it answers without more tools */
    int painting;                   /* pictures being made (the ring goes purple) */
    int voice_at, voice_n;          /* its voice being made: part at of n (0 of 0: its server starts); the ring
                                     * goes green while it's made or heard (voice_say_busy) */
    int call_paints;                /* the tool call running now is a picture */
    int painted;                    /* this answer called make_picture for its picture (made or not): no other */
    int paint_calls;                /* how often it called */
} A;

static void show_bar(int open);
static void chat_marked(SxWidget *w, void *d);

/* ---- an icon alone (the general bar): no frame, a soft square under it on hover, a tip ---- */
/* the size buttons draw their icons at (the font's height and 2), so they look the same */
static int icon_px(SxApp *a) { return sx_font_height(a->font) + sx_pt(a, 6); }

typedef struct {
    SxWidget base;
    SxImage *im;
    char tip[400];
    char label[48];                 /* its name beside the icon ("" none: the icon alone) */
    int framed;                     /* a button's frame around it (the persona row) */
    int bare;                       /* no room: a word's icon alone (the tip says it) */
    int menu;                       /* a word of a menu bar (the top, the persona's), its icon in front */
} Icon;

#define MENU_ICON 13.5                /* a menu bar word's icon, pt (as slynxsys's sidebar) */
#define MENU_PAD 9                 /* room left and right of a menu bar word, pt */

/* the room between an icon and its name, and round them both */
static int icon_gap(SxApp *a) { return sx_pt(a, 4.5); }

static void icon_paint(SxWidget *w, SxCanvas *c)
{
    Icon *i = (Icon *) w;
    SxApp *a = w->win->app;
    if (i->menu) {                  /* the menu bar: the word, filled under the mouse as the theme hovers */
        if (w->hover || w->pressed) {
            XftColor soft;
            sx_color_mix(a, &a->theme.bg, &a->theme.fg, w->pressed ? a->theme.pressed : a->theme.hover, &soft);
            sx_fill(c, &soft, w->x, w->y, w->w, w->h);
            XftColorFree(a->dpy, a->visual, a->cmap, &soft);
        }
        int tx = w->x + sx_pt(a, MENU_PAD);
        if (i->im) {                /* its icon in front */
            int isz = sx_pt(a, MENU_ICON);
            sx_image_draw(c, i->im, tx, w->y + (w->h - isz) / 2, isz, isz);
            tx += isz + sx_pt(a, 6);
        }
        if (!i->bare || !i->im)
            sx_text(c, a->font, &a->theme.fg, tx, w->y + (w->h - sx_font_height(a->font)) / 2, i->label);
        return;
    }
    if (i->framed) {
        XftColor fill;
        sx_color_mix(a, &a->theme.surface, &a->theme.accent, w->pressed ? 30 : w->hover ? 15 : 0, &fill);
        sx_rrect_border(c, &fill, &a->theme.border, w->x, w->y, w->w, w->h, sx_line_px(a, a->theme.radius),
                        sx_pt(a, 0.75));
        XftColorFree(a->dpy, a->visual, a->cmap, &fill);
    } else if (w->hover || w->pressed) {
        XftColor soft;
        sx_color_mix(a, &a->theme.bg, &a->theme.accent, w->pressed ? 35 : 20, &soft);
        sx_rrect(c, &soft, w->x, w->y, w->w, w->h, sx_pt(a, 3));
        XftColorFree(a->dpy, a->visual, a->cmap, &soft);
    }
    int s = icon_px(a);
    if (!*i->label) {
        if (i->im)
            sx_image_draw(c, i->im, w->x + (w->w - s) / 2, w->y + (w->h - s) / 2, s, s);
        return;
    }
    int x = w->x + icon_gap(a);     /* the icon, then its name */
    if (i->im)
        sx_image_draw(c, i->im, x, w->y + (w->h - s) / 2, s, s);
    sx_text(c, a->font, &a->theme.fg, x + s + icon_gap(a), w->y + (w->h - sx_font_height(a->font)) / 2, i->label);
}

static void icon_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    Icon *i = (Icon *) w;
    *width = *height = i->framed ? sx_control_height(a) + sx_pt(a, 4.5) : icon_px(a) + sx_pt(a, 3);
    if (i->menu) {
        *width = sx_text_width(a, a->font, i->label) + 2 * sx_pt(a, MENU_PAD)
                 + (i->im ? sx_pt(a, MENU_ICON) + sx_pt(a, 6) : 0);
        if (i->bare && i->im)
            *width = sx_pt(a, MENU_ICON) + 2 * sx_pt(a, MENU_PAD);
        *height = sx_control_height(a);
        return;
    }
    if (*i->label)
        *width = icon_gap(a) + icon_px(a) + icon_gap(a) + sx_text_width(a, a->font, i->label) + 2 * icon_gap(a);
}

static void icon_motion(SxWidget *w, int x, int y)
{
    (void) x;
    (void) y;
    sx_tip(w, w->x, w->y, w->w, w->h, ((Icon *) w)->tip);
}

static void icon_release(SxWidget *w, int x, int y, int inside)
{
    (void) x;
    (void) y;
    if (inside)
        sx_widget_changed(w);
}

static void icon_destroy(SxWidget *w)
{
    if (((Icon *) w)->im)
        sx_image_free(((Icon *) w)->im);
}

static const SxClass ICON = { .name = "icon", .paint = icon_paint, .size = icon_size, .motion = icon_motion,
                              .release = icon_release, .destroy = icon_destroy };


/* ---- a small button that lights up while it's on (the chat's tools) ---- */
typedef struct {
    SxWidget base;
    char text[40];
    int on;
} Pill;

static void pill_paint(SxWidget *w, SxCanvas *c)
{
    Pill *b = (Pill *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int r = w->h / 2;
    if (b->on) {
        sx_rrect(c, &t->accent, w->x, w->y, w->w, w->h, r);
    } else {
        XftColor soft;
        sx_color_mix(a, &t->bg, &t->surface, w->hover ? 100 : 60, &soft);
        sx_rrect_border(c, &soft, &t->border, w->x, w->y, w->w, w->h, r, sx_pt(a, 0.75));
        XftColorFree(a->dpy, a->visual, a->cmap, &soft);
    }
    int tw = sx_text_width(a, a->font_small, b->text);
    sx_text(c, a->font_small, b->on ? &t->accent_text : &t->dim, w->x + (w->w - tw) / 2,
            w->y + (w->h - sx_font_height(a->font_small)) / 2, b->text);
}

static void pill_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_text_width(a, a->font_small, ((Pill *) w)->text) + sx_pt(a, 18);
    *height = sx_font_height(a->font_small) + sx_pt(a, 7.5);
}

static void pill_release(SxWidget *w, int x, int y, int inside)
{
    (void) x;
    (void) y;
    if (!inside)
        return;
    ((Pill *) w)->on = !((Pill *) w)->on;
    sx_widget_redraw(w);
    sx_widget_changed(w);
}

static const SxClass PILL = { .name = "pill", .paint = pill_paint, .size = pill_size, .release = pill_release };

static SxWidget *pill_new(SxWindow *win, const char *text)
{
    Pill *b = calloc(1, sizeof *b);
    if (!b)
        return NULL;
    b->base.cls = &PILL;
    b->base.visible = 1;
    snprintf(b->text, sizeof b->text, "%s", text);
    sx_window_add(win, &b->base);
    return &b->base;
}

/* ---- the context meter (as AIcove's): a bar, orange from LC_TRIGGER on ---- */
typedef struct {
    SxWidget base;
    int used, n_ctx;
    char tip[700];
    XftColor orange;
    int have_orange;
} Meter;

/* 12345 -> 12.3k, for the context meter */
static void short_n(int n, char *out, size_t len)
{
    if (n >= 1000)
        snprintf(out, len, "%.1fk", n / 1000.0);
    else
        snprintf(out, len, "%d", n);
}

static void meter_paint(SxWidget *w, SxCanvas *c)
{
    Meter *m = (Meter *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    if (!m->have_orange)
        m->have_orange = XftColorAllocName(a->dpy, a->visual, a->cmap, "#d08a20", &m->orange);
    sx_rrect_border(c, &t->surface, &t->border, w->x, w->y, w->w, w->h, sx_pt(a, 3), sx_pt(a, 0.75));
    double share = m->n_ctx > 0 ? (double) m->used / m->n_ctx : 0;
    int fw = (int) ((w->w - 2) * (share > 1 ? 1 : share));
    if (fw > 0) {                   /* softer than the accent itself, so the words on it stay readable */
        XftColor fill;
        sx_color_mix(a, &t->surface, share >= LC_TRIGGER && m->have_orange ? &m->orange : &t->accent, 55, &fill);
        sx_rrect(c, &fill, w->x + 1, w->y + 1, fw, w->h - 2, sx_pt(a, 2.25));
        XftColorFree(a->dpy, a->visual, a->cmap, &fill);
    }
    char u[32], n[32], text[120];
    short_n(m->used, u, sizeof u);
    short_n(m->n_ctx, n, sizeof n);
    /* TRANSLATORS: tokens the next message takes; the model's context; the share */
    snprintf(text, sizeof text, _("Context %s of %s (%.0f%%)"), u, n, share * 100);
    int tw = sx_text_width(a, a->font_small, text), th = sx_font_height(a->font_small);
    sx_text(c, a->font_small, &t->fg, w->x + (w->w - tw) / 2, w->y + (w->h - th) / 2, text);
}

static void meter_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 172.5);
    *height = sx_pt(w->win->app, 13.5);
}

static void meter_motion(SxWidget *w, int x, int y)
{
    (void) x;
    (void) y;
    sx_tip(w, w->x, w->y, w->w, w->h, ((Meter *) w)->tip);
}

static void meter_destroy(SxWidget *w)
{
    Meter *m = (Meter *) w;
    if (m->have_orange)
        XftColorFree(w->win->app->dpy, w->win->app->visual, w->win->app->cmap, &m->orange);
}

static const SxClass METER = { .name = "meter", .paint = meter_paint, .size = meter_size, .motion = meter_motion,
                               .destroy = meter_destroy };

static SxWidget *meter_new(SxWindow *win)
{
    Meter *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->base.cls = &METER;
    sx_window_add(win, &m->base);
    return &m->base;
}

static int meter_used(SxWidget *w) { return ((Meter *) w)->used; }

static void meter_set(SxWidget *w, int used, int n_ctx)
{
    Meter *m = (Meter *) w;
    m->used = used;
    m->n_ctx = n_ctx;
    char u[32], n[32];
    text_commas(used, u, sizeof u);
    text_commas(n_ctx, n, sizeof n);
    snprintf(m->tip, sizeof m->tip,
             _("The next message takes about %s of the model's %s tokens of context: the persona's prompt, "
               "its memories and tools, and this chat. From %.0f%% on the oldest messages are summarised "
               "(\"Story so far\" above the chat)."), u, n, LC_TRIGGER * 100);
    sx_widget_redraw(w);
}

static void pill_set(SxWidget *w, int on)
{
    ((Pill *) w)->on = !!on;
    sx_widget_redraw(w);
}

/* ---- the grips (libslynx's) on the message field's top edge and the strip's: dragged up, taller ---- */
static int GRIP_FROM;                   /* the height when the drag began */

static void grip_drag(SxWidget *w, int moved, int phase, void *data)
{
    int strip = data != NULL;           /* the strip's grip (else the message field's) */
    if (phase == SX_GRIP_START) {
        GRIP_FROM = strip ? log_height(A.log) : A.input->h;
        return;
    }
    if (phase == SX_GRIP_DONE)
        return;
    int h = GRIP_FROM - moved;          /* up: taller */
    if (strip)                          /* the strip: in whole rows */
        log_set_rows(A.log, (h + log_row_height(A.log) / 2) / log_row_height(A.log));
    else
        A.input_h = h > sx_pt(w->win->app, 30) ? h : sx_pt(w->win->app, 30);
    sx_window_relayout(w->win);
}

static SxWidget *grip_new(SxWindow *win, int strip)
{
    SxWidget *g = sx_grip_new(win, 0);
    sx_grip_on_drag(g, grip_drag, strip ? (void *) 1 : NULL);
    return g;
}

static SxWidget *icon_new(SxWindow *win, const char *name, const char *tip)
{
    Icon *i = calloc(1, sizeof *i);
    if (!i)
        return NULL;
    i->base.cls = &ICON;
    i->base.visible = 1;
    i->base.focusable = 0;
    i->im = sx_icon_load(win->app, name, icon_px(win->app));
    snprintf(i->tip, sizeof i->tip, "%s", tip);
    sx_window_add(win, &i->base);
    return &i->base;
}

static SxWidget *icon_button(SxWindow *win, const char *name, const char *tip)
{
    SxWidget *w = icon_new(win, name, tip);
    if (w)
        ((Icon *) w)->framed = 1;
    return w;
}

/* a word in the menu bar at the top, its icon in front (slynx's own, else the icon theme's) */
static SxWidget *menu_item(SxWindow *win, const char *icon, const char *label, const char *tip)
{
    Icon *i = calloc(1, sizeof *i);
    if (!i)
        return NULL;
    i->base.cls = &ICON;
    i->base.visible = 1;
    i->menu = 1;
    i->im = sx_icon_load_ours(win->app, icon, sx_pt(win->app, MENU_ICON));
    if (!i->im)
        i->im = sx_icon_load(win->app, icon, sx_pt(win->app, MENU_ICON));
    snprintf(i->label, sizeof i->label, "%s", label);
    snprintf(i->tip, sizeof i->tip, "%s", tip);
    sx_window_add(win, &i->base);
    return &i->base;
}

/* the same with its name beside the icon (the persona row) */
static void show_chosen(void);
static void send_message(void);
static void again_now(void);
static void picture_says(const char *text);
static void start_answer(void);

/* a line in the strip at the bottom (it may not be there yet while the window is built) */
#define tell(...) do { if (A.log) log_add(A.log, __VA_ARGS__); } while (0)

/* ---- 🎤: hold to talk, let go, the words land in the message field ---- */
static void heard(const char *text, const char *error, void *data);

static void mic_press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    (void) y;
    if (button != 1 || A.mic_on)
        return;
    char msg[300];
    if (!listen_begin(w->win->app, heard, NULL, msg, sizeof msg)) {
        tell("%s", msg);
        return;
    }
    A.mic_on = 1;
    tell("%s", _("Listening … let go when you're done"));
}

static void mic_release(SxWidget *w, int x, int y, int inside)
{
    (void) w;
    (void) x;
    (void) y;
    (void) inside;                  /* let go anywhere: the recording ends */
    if (!A.mic_on)
        return;
    A.mic_on = 0;
    listen_end();
    tell("%s", _("Writing it down …"));
}

static const SxClass MIC = { .name = "mic", .paint = icon_paint, .size = icon_size, .motion = icon_motion,
                             .press = mic_press, .release = mic_release, .destroy = icon_destroy };

/* slynxsys's dialog.c (the persona window) asks for the app this way */
SxApp *sys_app(void) { return A.app; }

static int column_w(void) { return sx_pt(A.app, 210); }
static int pad(void) { return sx_space(A.app, SX_TO_LABEL); }

/* ---- the header: who, and on what ---- */
/* the dropdown's entries: ours (0 … nl-1), then other machines' (nl …) */
static int n_entries(void) { return A.nl + A.nr; }
static const char *ename(int i) { return i < A.nl ? A.l[i].name : A.r[i - A.nl].name; }
static int is_remote(int i) { return i >= A.nl; }

/* a model runs or is on its way, here or through a tunnel */
static int something_runs(void)
{
    return llama_running(NULL, 0) || remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0);
}

/* the other machine's model the tunnel brings, -1 none */
static int remote_index(void)
{
    char host[64], id[96];
    if (!remote_tunnel(LLAMA_PORT, host, sizeof host, id, sizeof id))
        return -1;
    for (int i = 0; i < A.nr; i++)
        if (!strcmp(A.r[i].host, host) && !strcmp(A.r[i].id, id))
            return A.nl + i;
    return -1;
}

/* the dropdown's model that runs now (its llama-server process), -1 none */
static int running_index(void)
{
    char file[1100];
    if (!llama_running(file, sizeof file))
        return remote_index();
    for (int i = 0; i < A.nl; i++) {
        char full[1100];
        if (!*A.l[i].model || *A.l[i].host)
            continue;
        llama_file(A.l[i].model, full, sizeof full);
        if (!strcmp(full, file))
            return i;
    }
    return remote_index();
}

static void show_model(void)
{
    char t[700];
    int run = running_index(), chosen = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    int same = *A.running && run >= 0 && run == chosen;     /* the chosen one runs: a green dot in the list says it */
    sx_dropdown_dot(A.mdrop, same ? run : -1);
    if (*A.saying) {
        snprintf(t, sizeof t, "%s", A.saying);
    } else if (A.stream && A.thinking) {
        snprintf(t, sizeof t, "%s", _("thinking …"));
    } else if (A.start_next >= 0) {
        snprintf(t, sizeof t, _("Switching to %s …"), ename(A.start_next));
    } else if (A.starting >= 0) {
        snprintf(t, sizeof t, _("Starting %s …"), ename(A.starting));
    } else if (!*A.running) {
        if (run >= 0)
            snprintf(t, sizeof t, _("Loading %s …"), ename(run));
        else if (llama_running(NULL, 0))
            snprintf(t, sizeof t, "%s", _("Loading …"));
        else
            snprintf(t, sizeof t, "%s", A.nl ? _("No model runs")
                                              : _("No models (slynxsys → AI → Chat)"));
    } else {
        char m[300];
        if (run >= 0) {
            snprintf(m, sizeof m, "%s", ename(run));
        } else {                    /* not one of slynxsys's: the file's name without .gguf */
            const char *b = strrchr(A.running, '/') ? strrchr(A.running, '/') + 1 : A.running;
            snprintf(m, sizeof m, "%s", b);
            size_t l = strlen(m);
            if (l > 5 && !strcasecmp(m + l - 5, ".gguf"))
                m[l - 5] = 0;
        }
        const Persona *p = A.np && A.chosen ? &A.p[A.cur] : NULL;
        if (p && !persona_likes_model(p, A.running)) {
            /* its models by the names slynxsys shows (a file name when slynxsys doesn't know it) */
            char likes[600] = "", list[512];
            snprintf(list, sizeof list, "%s", p->models);
            for (char *save = NULL, *one = strtok_r(list, ",", &save); one; one = strtok_r(NULL, ",", &save)) {
                sx_trim(one);
                const char *shown = one;
                for (int i = 0; i < A.nl; i++)
                    if (!strcasecmp(A.l[i].id, one))
                        shown = A.l[i].name;
                size_t l = strlen(likes);
                snprintf(likes + l, sizeof likes - l, "%s%s", l ? ", " : "", shown);
            }
            /* TRANSLATORS: the model that runs; the persona's name; the models it likes */
            if (same)
                snprintf(t, sizeof t, _("%s prefers %s"), p->name, likes);
            else
                snprintf(t, sizeof t, _("runs: %s   ·   %s prefers %s"), m, p->name, likes);
        }
        else if (same)
            *t = 0;
        else
            snprintf(t, sizeof t, _("runs: %s"), m);
    }
    if (voice_say_busy()) {             /* its voice: where it is */
        size_t l = strlen(t);
        if (A.voice_n > 1)
            /* TRANSLATORS: after "runs: …": the spoken answer being made, part 3 of 7 */
            snprintf(t + l, sizeof t - l, _("   ·   voice: part %d of %d"), A.voice_at, A.voice_n);
        else
            snprintf(t + l, sizeof t - l, "%s", A.voice_n ? _("   ·   voice") : _("   ·   voice: starting …"));
        if (!l) {                       /* nothing before it: without its dot */
            size_t skip = strspn(t, " \xc2\xb7");
            memmove(t, t + skip, strlen(t + skip) + 1);
        }
    }
    sx_label_set(A.model, t);
    if (A.model_says != (*t != 0)) {    /* its line in a narrow window: there only when it says something */
        A.model_says = *t != 0;
        sx_window_relayout(A.win);
    }
    /* the portrait's ring: thinking, writing, a model loading, speaking, or quiet */
    int state = FACE_QUIET;
    if (A.painting)
        state = FACE_PAINTING;
    else if (voice_say_busy() && !A.stream)
        state = FACE_SPEAKING;
    else if (A.tooling)
        state = FACE_THINKING;
    else if (A.stream)
        state = A.thinking ? FACE_THINKING : FACE_WRITING;
    else if (A.starting >= 0 || A.start_next >= 0 || (!*A.running && something_runs()))
        state = FACE_LOADING;
    if (A.portrait)
        face_state(A.portrait, state);
}

/* Start, or Stop when the chosen one runs (or is starting) */
static void update_button(void)
{
    int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    int stop = sel >= 0 && (A.starting == sel || A.start_next == sel || running_index() == sel);
    sx_button_set_text(A.mbutton, stop ? _("Stop") : _("Start"));
    sx_widget_disable(A.mbutton, sel < 0);
    sx_widget_disable(A.mdrop, !n_entries());
    show_model();                   /* chosen and running the same one or not */
    sx_window_relayout(A.win);
}

static void measure(int again);
static void sofar_update(int who);
static void drop_answer(int button, const char *text, int ticked, void *d);
static int index_of(const char *id);

/* llama-server's /props: how big its context is, and whether its model can call tools */
static void props_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    SxJson *j = code == 0 ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    long n = sx_json_int(sx_json_get(sx_json_get(j, "default_generation_settings"), "n_ctx"), 0);
    A.n_ctx = n > 0 ? (int) n : 0;
    if (!sx_json_bool(sx_json_get(sx_json_get(j, "chat_template_caps"), "supports_tool_calls"), 1))
        A.no_calls = 1;             /* older servers don't say: it can, until one refuses (on_done) */
    sx_json_free(j);
}

static void end_answer(const char *error);
static void next_call(void);
static void mark_sounds(int who, SxWidget *chat);

static void models_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    *A.running = 0;
    SxJson *j = code == 0 ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    SxJson *first = sx_json_at(sx_json_get(j, "data"), 0);
    const char *id = sx_json_str(sx_json_get(first, "id"));
    if (!id)
        id = sx_json_str(sx_json_get(sx_json_at(sx_json_get(j, "models"), 0), "name"));
    if (id)
        snprintf(A.running, sizeof A.running, "%s", id);
    sx_json_free(j);
    static char asked[300];         /* its context: asked once for each model that runs */
    if (strcmp(asked, A.running)) {
        snprintf(asked, sizeof asked, "%s", A.running);
        A.n_ctx = 0;
        A.no_calls = 0;
        if (*A.running) {
            char *argv[] = { "curl", "-s", "--max-time", "2", (char *) ai_url("/props"), NULL };
            sx_run_async(A.app, argv, NULL, NULL, SX_RUN_QUIET, props_done, NULL);
        }
    }
    if (*A.running && A.starting >= 0) {   /* it answers: started */
        tell(_("%s runs"), ename(A.starting));
        A.starting = -1;
    }
    if (*A.running && A.resume && A.starting < 0 && A.start_next < 0) {    /* back: the answer goes on */
        A.resume = 0;
        if (A.cancel)
            end_answer(NULL);
        else
            next_call();
    }
    if (*A.running && A.pending && A.starting < 0 && A.start_next < 0) {
        A.pending = 0;
        if (A.again_in)
            again_now();
        else
            send_message();
    }
    show_model();
    update_button();
    measure(0);
}

/* what answers: asked in the background (curl, two seconds at most) */
static void check_model(void)
{
    char *argv[] = { "curl", "-s", "--max-time", "2", (char *) ai_url("/v1/models"), NULL };
    sx_run_async(A.app, argv, NULL, NULL, SX_RUN_QUIET, models_done, NULL);
}

/* slynxsys's models into the dropdown (read anew: they may have changed there) */
/* ---- where pictures and voice are made (the dropdowns beside their switches) ---- */
/* the same setting as slynxsys → AI → Defaults (pictures-server, voice-server): "@host" that machine */
static const int FROM_KIND[2] = { TOOL_KIND_PICTURES, TOOL_KIND_VOICE };

static void load_sources(void)
{
    if (!A.from_drop[0])
        return;
    for (int k = 0; k < 2; k++) {
        char hosts[8][64];
        int nh = remote_helper_hosts(tool_kind_prefixes(FROM_KIND[k]), hosts, 8), n = 0, sel = 0;
        char choice[160];
        ai_server_choice(FROM_KIND[k], choice, sizeof choice);
        const char *want = *choice == '@' ? choice + 1 : NULL;
        snprintf(A.from_host[k][n], 64, "here");
        /* TRANSLATORS: where pictures / voice are made: this computer */
        snprintf(A.from_label[k][n], 80, "%s", _("here"));
        A.from_names[k][n] = A.from_label[k][n];
        n++;
        for (int i = 0; i < nh; i++) {
            if (!sx_fitsn(A.from_host[k][n], 64, "%s", hosts[i]))   /* a cut host name is another machine */
                continue;
            snprintf(A.from_label[k][n], 80, "🖥 %.60s", hosts[i]);
            A.from_names[k][n] = A.from_label[k][n];
            if (want && !strcmp(want, hosts[i]))
                sel = n;
            n++;
        }
        A.from_n[k] = n;
        sx_dropdown_set_items(A.from_drop[k], A.from_names[k], n, sel);
        sx_widget_show(A.from_drop[k], A.np && A.chosen && n > 1);
    }
    sx_window_relayout(A.win);
}

static void from_changed(SxWidget *w, void *d)
{
    int k = (int) (intptr_t) d, i = sx_dropdown_get(w);
    if (i < 0 || i >= A.from_n[k])
        return;
    /* here: what Defaults says when that's one of this machine's (else Auto); a machine: "@host" */
    char choice[160], v[80];
    ai_server_choice(FROM_KIND[k], choice, sizeof choice);
    if (i)
        snprintf(v, sizeof v, "@%.70s", A.from_host[k][i]);
    else
        snprintf(v, sizeof v, "%.79s", *choice == '@' ? "" : choice);
    sx_setting_put("ai", ai_server_key(FROM_KIND[k]), v);
    sx_settings_save(A.app, "ai");
    tell(k ? _("Voice: from %s now") : _("Pictures: made %s now"),
         i ? A.from_label[k][i] : _("here"));
}

static void load_models(void)
{
    char was[160] = "";             /* the one chosen: "id" here, "host/id" another machine's */
    int cur = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (cur >= 0 && cur < A.nl)
        snprintf(was, sizeof was, "%s", A.l[cur].id);
    else if (cur >= A.nl && cur < n_entries())
        snprintf(was, sizeof was, "%s/%s", A.r[cur - A.nl].host, A.r[cur - A.nl].id);
    if (A.starting >= 0 || A.start_next >= 0)
        return;                     /* not while one is starting: the indexes must stay */
    A.nl = llama_launchers_load(A.l, 64);
    RemoteItem all[REMOTE_MAX];
    int na = remote_known(all, REMOTE_MAX);
    A.nr = 0;
    for (int i = 0; i < na; i++)    /* the other machines' models (their helpers go elsewhere) */
        if (all[i].kind == RK_MODEL && all[i].present)
            A.r[A.nr++] = all[i];
    const char *names[64 + REMOTE_MAX];
    int sel = 0;
    for (int i = 0; i < A.nl; i++) {        /* ours, 👁 when it has eyes */
        const Launcher *l = &A.l[i];
        if (*l->host)
            /* TRANSLATORS: a model; the machine it runs on */
            snprintf(A.lnames[i], sizeof A.lnames[i], _("%s (on %s)"), l->name, l->host);
        else if (!l->present)
            snprintf(A.lnames[i], sizeof A.lnames[i], _("%s (its file is missing)"), l->name);
        else
            snprintf(A.lnames[i], sizeof A.lnames[i], "%s%s", l->name, *l->eyes ? "  👁" : "");
        names[i] = A.lnames[i];
        if (*was && !strcmp(l->id, was))
            sel = i;
    }
    for (int i = 0; i < A.nr; i++) {        /* the other machines': 🖥 and its name, as AIcove */
        const RemoteItem *r = &A.r[i];
        char *line = A.lnames[A.nl + i];
        snprintf(line, sizeof A.lnames[0], "%s%s  🖥 %s%s", r->name, r->eyes ? "  👁" : "", r->host,
                 remote_available(r->host) ? "" : _(" (unavailable)"));
        names[A.nl + i] = line;
        char key[160];
        snprintf(key, sizeof key, "%s/%s", r->host, r->id);
        if (*was && !strcmp(key, was))
            sel = A.nl + i;
    }
    sx_dropdown_set_items(A.mdrop, names, n_entries(), n_entries() ? sel : -1);
    load_sources();                 /* the other machines answered: their image servers and voices too */
}

/* the other machines asked again, in the background; the list follows when they've answered */
static void machine_answered(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    char *host = data;
    int was = remote_available(host), ok = remote_store(host, code, out);
    if (ok != was)
        tell(ok ? _("%s is available") : _("%s is unavailable"), host);
    free(host);
    load_models();
    update_button();
}

static void ask_machines(void)
{
    char hosts[16][64];
    int n = remote_machines(hosts, 16);
    for (int i = 0; i < n; i++) {
        char *argv[8], buf[1024], *host = strdup(hosts[i]);
        remote_ask_argv(hosts[i], argv, buf, sizeof buf);
        if (host && sx_run_async(A.app, argv, NULL, NULL, SX_RUN_STDERR, machine_answered, host) < 0)
            free(host);
    }
}

/* the persona's own model chosen (the first of its models: that slynxsys has), else what runs */
static void choose_for_persona(void)
{
    if (!n_entries() || A.starting >= 0 || A.start_next >= 0)
        return;
    if (A.np && A.chosen && *A.p[A.cur].models) {
        char list[512];
        snprintf(list, sizeof list, "%s", A.p[A.cur].models);
        for (char *save = NULL, *one = strtok_r(list, ",", &save); one; one = strtok_r(NULL, ",", &save)) {
            sx_trim(one);
            for (int i = 0; i < A.nl; i++)
                if (!strcasecmp(A.l[i].id, one)) {
                    sx_dropdown_set(A.mdrop, i);
                    return;
                }
        }
    }
    int run = running_index();
    if (run >= 0) {
        sx_dropdown_set(A.mdrop, run);
        return;
    }
    /* none runs: slynxsys → AI → Defaults' chat model ("id" here, "host/id" another machine's) */
    const char *def = sx_setting_get("ai", "chat-model");
    for (int i = 0; def && *def && i < n_entries(); i++) {
        char key[200];
        if (i < A.nl)
            snprintf(key, sizeof key, "%s", A.l[i].id);
        else
            snprintf(key, sizeof key, "%s/%s", A.r[i - A.nl].host, A.r[i - A.nl].id);
        if (!strcmp(key, def)) {
            sx_dropdown_set(A.mdrop, i);
            return;
        }
    }
}

static void note(const char *text)
{
    if (A.np && A.chosen)
        chat_add(A.chats[A.cur], CHAT_NOTE, text);
    tell("%s", text);
}

/* the waiting, every half second: the old one gone (then the new one starts), the new one answering */
static void wait_tick(SxApp *app, void *data);

static void wait_again(int ms)
{
    if (A.timer)
        sx_after_cancel(A.app, A.timer);
    A.timer = sx_after(A.app, ms, wait_tick, NULL);
}

static void start_now(int i)
{
    char msg[700];
    int ok;
    if (is_remote(i)) {             /* there, then the tunnel here (whatever ran here goes first) */
        tell(_("Starting %s on %s …"), ename(i), A.r[i - A.nl].host);
        ok = remote_start(&A.r[i - A.nl], msg, sizeof msg);
    } else {
        ok = llama_start(&A.l[i], msg, sizeof msg);
    }
    if (ok) {
        *A.running = 0;                 /* the one before is gone: your next message waits for this one */
        A.starting = i;
        A.ticks = 0;
        if (A.log && !is_remote(i))
            log_restart(A.log);     /* its log begins anew */
        tell(_("Starting %s"), ename(i));
        wait_again(1000);
    } else {
        note(msg);
    }
}

static void wait_tick(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    A.timer = 0;
    A.ticks++;
    if (A.start_next >= 0) {
        if (llama_running(NULL, 0)) {
            if (A.ticks < 40) {     /* 20 s */
                wait_again(500);
            } else {
                note(_("The running model doesn't stop."));
                A.start_next = -1;
            }
        } else {
            int i = A.start_next;
            A.start_next = -1;
            start_now(i);
        }
    } else if (A.starting >= 0) {
        if (!something_runs()) {      /* it ended while loading */
            char m[600];
            snprintf(m, sizeof m, _("%s stopped while starting (~/.cache/slynx/llama-server.log)"),
                     ename(A.starting));
            note(m);
            A.starting = -1;
            A.pending = 0;
            if (A.resume) {         /* the answer it was coming back for ends here */
                A.resume = 0;
                A.tooling = 0;
                end_answer(NULL);
            }
        } else if (A.ticks < 1200) {        /* asked until it answers (10 minutes at most) */
            check_model();
            wait_again(A.ticks < 20 ? 1000 : 3000);
        } else {
            A.starting = -1;
            if (A.resume) {
                A.resume = 0;
                A.tooling = 0;
                end_answer(_("No model answers."));
            }
        }
    } else if (A.pending) {         /* a message waits for a model that loads (started elsewhere) */
        if (A.ticks < 600 && something_runs()) {
            check_model();
            wait_again(1000);
        } else {
            A.pending = 0;
            note(_("No model runs."));
        }
    }
    show_model();
    update_button();
}

/* the chosen model started (another one that runs is stopped first); 0: it can't be (msg says) */
static int start_model(int sel)
{
    char msg[700];
    if (is_remote(sel)) {           /* another machine's: remote_start puts away whatever runs here */
        start_now(sel);
        if (A.starting != sel)
            return 0;
        show_bar(0);
        return 1;
    }
    if (*A.l[sel].host) {
        snprintf(msg, sizeof msg, _("%s runs on %s"), A.l[sel].name, A.l[sel].host);
        note(msg);
        return 0;
    }
    if (remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0)) {     /* another machine's runs: it goes first */
        remote_leave_port(LLAMA_PORT, msg, sizeof msg);    /* in the middle of somebody else's answer: it runs on there */
        tell("%s", msg);
    }
    if (llama_running(NULL, 0)) {   /* another one runs: it goes first (one port, one model) */
        if (!llama_stop(msg, sizeof msg)) {
            note(msg);
            return 0;
        }
        *A.running = 0;
        A.starting = -1;
        A.start_next = sel;
        tell(_("Stopping the running model for %s"), ename(sel));
        A.ticks = 0;
        wait_again(500);
    } else {
        start_now(sel);
        if (A.starting != sel)
            return 0;
    }
    show_bar(0);                    /* a model starts: the chat gets the room */
    return 1;
}

/* the persona's model: runs (1), is on its way (1), or can't (0) */
static int model_wanted(void)
{
    int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (sel < 0)
        return 0;
    if (A.starting == sel || A.start_next == sel)
        return 1;
    if (running_index() == sel)
        return 1;
    if (A.pic_of >= 0 || voice_say_making()) { /* the answer's picture or voice is being made: the model
                                                * comes after them (model_back), never cutting them off */
        A.bring_back = 1;
        return 1;
    }
    int ok = start_model(sel);
    A.refused = ok ? 0 : time(NULL);
    show_model();
    update_button();
    return ok;
}

static void mbutton_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (sel < 0)
        return;
    char msg[700];
    if (A.starting == sel || A.start_next == sel || running_index() == sel) {     /* Stop */
        A.bring_back = 0;               /* you stopped it: it stays off */
        tell(_("Stopping %s"), ename(sel));
        A.start_next = -1;
        A.starting = -1;
        A.pending = 0;
        if (remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0)) {   /* there, and the tunnel here */
            remote_stop_port(LLAMA_PORT, msg, sizeof msg);
            tell("%s", msg);
        } else if (!llama_stop(msg, sizeof msg))
            note(msg);
        *A.running = 0;
        A.ticks = 0;
        wait_again(500);
    } else {
        start_model(sel);
    }
    show_model();
    update_button();
}

/* typing: the persona's model starts (the first key is enough) */
/* something starts working (a key typed, Send, Start, a picture): the bar closes, the chat gets the room */
static void close_bar(void)
{
    if (A.bar && A.np && A.chosen)
        show_bar(0);
}

static void input_changed(SxWidget *w, void *d)
{
    (void) d;
    static int was = 1;             /* its rows: a new count lays the window out again (it grows) */
    int rows = sx_textbox_rows_for(w, w->w);
    if (rows != was) {
        was = rows;
        sx_window_relayout(A.win);
    }
    if (!A.np || !A.chosen || !*sx_textbox_get(w))
        return;
    close_bar();
    if (A.stream || time(NULL) - A.refused < 15)
        return;
    model_wanted();
}

/* the words heard: after what's in the field already, the cursor at their end; like typing, they
 * start the persona's model. Never sent by themselves: you read them first. */
static void heard(const char *text, const char *error, void *data)
{
    (void) data;
    if (!text) {
        tell("%s", error ? error : _("Nothing heard."));
        return;
    }
    const char *now = sx_textbox_get(A.input);
    size_t n = strlen(now), tl = strlen(text);
    char *all = malloc(n + tl + 2);
    if (!all)
        return;
    int gap = n && now[n - 1] != ' ' && now[n - 1] != '\n';
    snprintf(all, n + tl + 2, "%s%s%s", now, gap ? " " : "", text);
    sx_textbox_set(A.input, all);
    free(all);
    sx_textbox_cursor_end(A.input);
    sx_window_focus(A.win, A.input);
    tell("%s", _("Heard: in the field, Send when it's right"));
    if (A.np && A.chosen) {
        close_bar();
        if (!A.stream)
            model_wanted();
    }
    sx_window_relayout(A.win);
}

static void mdrop_changed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    update_button();
}

/* ---- sending, and the answer as it comes ---- */
static void set_busy(int busy)
{
    sx_button_set_text(A.send, busy ? _("Stop") : _("Send"));
    show_model();                   /* the ring */
    measure(0);                     /* hidden while busy */
    sx_window_relayout(A.win);
}

/* ↓ on the portrait: an answer finished further down than you are; it goes once you're there */
static void badge_watch(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    A.badge_timer = 0;
    if (!A.np || chat_at_end(A.chats[A.cur])) {
        face_badge(A.portrait, 0);
        return;
    }
    A.badge_timer = sx_after(A.app, 300, badge_watch, NULL);
}

static void badge_off(void)
{
    face_badge(A.portrait, 0);
    if (A.badge_timer)
        sx_after_cancel(A.app, A.badge_timer);
    A.badge_timer = 0;
}

static void portrait_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np)
        chat_to_end(A.chats[A.cur]);
    badge_off();
}

static void on_piece(const char *text, void *data)
{
    (void) data;
    if (A.thinking) {
        A.thinking = 0;
        show_model();
    }
    const char *had = chat_text(A.chats[A.stream_of], A.answer);
    if (!*had)                          /* no empty lines before the answer */
        while (*text == '\n')
            text++;
    else if (A.text_gap && *text) {     /* a new round after tools: a paragraph of its own */
        size_t l = strlen(had);
        if (had[l - 1] != '\n')
            chat_append(A.chats[A.stream_of], A.answer, "\n\n");
    }
    if (*text)
        A.text_gap = 0;
    chat_append(A.chats[A.stream_of], A.answer, text);
}

static void on_thinking(const char *words, void *data)
{
    (void) data;
    if (words && *words) {          /* its words into the answer's fold */
        SxWidget *chat = A.chats[A.stream_of];
        if (A.think_gap && *chat_think(chat, A.answer))
            chat_think_add(chat, A.answer, "\n\n");
        A.think_gap = 0;
        chat_think_add(chat, A.answer, words);
    }
    if (!A.thinking) {
        A.thinking = 1;
        show_model();
    }
}

static void end_answer(const char *error);
static void speak(int who, SxWidget *chat, int i, int anew);
static void picture_after(int who, int i);
static void voice_after(int who, int i);
static void picture_busy(int on);
static void chat_folder(int who, char *out, size_t n);
static void tool_round(void);
static void answer_go(int who);
static void answer_now(int who);

static int model_sees(void);
static void find_picture(int who, const char *pic, char *out, size_t n);
static SxJson *picture_parts(const char *kind, const char *bytes, size_t n, const char *text);
static char *picture_bytes(const char *path, size_t *n);
static const char *picture_type(const char *path);
static void save_picture(int who, const char *from, const char *prefix, char *out, size_t n);
static SxJson *LOOKS;               /* pictures it looked at this round, a message each */
static char PIC_LOST[200];              /* a picture that couldn't be read for this answer: said at its end */

static void on_tool_calls(const char *calls, void *data)
{
    (void) data;
    free(A.calls);
    A.calls = strdup(calls);
}

static void on_done(const char *error, void *data)
{
    (void) data;
    A.stream = NULL;
    A.thinking = 0;
    if (!error && A.calls && !A.no_tools && !A.cancel && !A.stopped) {  /* it asked for tools: they first */
        tool_round();
        return;
    }
    /* a server started without its model's own template takes no tools: Web and Pictures the plain way then */
    if (error && strstr(error, "--jinja") && !A.no_calls && !A.rounds && !A.stopped &&
        (A.tools[A.stream_of] & (TOOL_WEB | TOOL_PICTURES | TOOL_NEWS))) {
        A.no_calls = 1;
        chat_remove(A.chats[A.stream_of], A.answer);
        if (A.web_log)                  /* your link is read already */
            answer_go(A.stream_of);
        else
            answer_now(A.stream_of);
        return;
    }
    end_answer(error);
}

static char OPENED[8][2000];            /* made up addresses you said yes to, in this answer (made_up) */
static int N_OPENED;

/* what was read for an answer, gone */
static void web_forget(void)
{
    N_OPENED = 0;
    free(A.web_ctx);
    A.web_ctx = NULL;
    sx_json_free(A.web_log);
    A.web_log = NULL;
    A.web_for = -1;
    A.web_n = A.web_i = 0;
}

/* a search or a page into this answer's list: kind "query" or "page", what it was, what came */
static void web_keep(const char *kind, const char *what, const char *found)
{
    SxJson *w = sx_json_new_object();
    sx_json_set(w, kind, sx_json_new_string(what ? what : ""));
    sx_json_set(w, "found", sx_json_new_string(found ? found : ""));
    if (!A.web_log)
        A.web_log = sx_json_new_array();
    sx_json_push(A.web_log, w);
}

static int news_on(int who);
static char *last_news(int who);

/* this answer so far: a page read */
static int has_read(void)
{
    for (size_t i = 0; i < sx_json_len(A.web_log); i++) {
        const SxJson *o = sx_json_at(A.web_log, i);
        if (sx_json_get(o, "page") && *sx_json_str_or(sx_json_get(o, "found"), "") == '[')
            return 1;
    }
    return 0;
}

/* the answer is over: tidy up, save, Send again */
static void end_answer(const char *error)
{
    SxWidget *chat = A.chats[A.stream_of];
    int stopped = A.stopped || A.cancel;    /* stopped by you: what came stays, nothing more for it */
    A.stopped = 0;
    free(A.calls);
    A.calls = NULL;
    sx_json_free(A.extra);
    A.extra = NULL;
    sx_json_free(LOOKS);
    LOOKS = NULL;
    sx_json_free(A.queue);
    A.queue = NULL;
    A.rounds = A.tooling = A.cancel = A.no_tools = 0;
    int painted = A.painted, shown = 0;     /* by make_picture; shown: it's in the chat */
    A.painted = A.paint_calls = 0;
    for (int i = A.answer + 1; painted && i < chat_count(chat); i++)
        shown |= chat_who(chat, i) == CHAT_PICTURE;
    free(A.tool_sum);
    A.tool_sum = NULL;
    int empty = A.answer < chat_count(chat) && !*chat_text(chat, A.answer);
    if (empty && *chat_think(chat, A.answer)) {    /* only thinking came: it stays, answer again under it */
        if (!error && !shown)
            error = _("Stopped.");
    } else if (empty && shown) {    /* only a picture came: that's the answer */
        chat_remove(chat, A.answer);
    } else if (empty) {            /* nothing came: no empty bubble left behind */
        chat_remove(chat, A.answer);
        /* and your words back into the field (when it's free), not left in the chat: sent again
         * they'd make two of yours in a row, which some models (Gemma) refuse */
        int you = A.answer - 1;
        if (history_answer_back(chat)) {    /* "answer again" brought nothing: the one before it is back */
            mark_sounds(A.stream_of, chat);
            A.answer = chat_count(chat);    /* nothing new: no picture, no voice for it */
        } else if (chat_who(chat, you) == CHAT_YOU && A.stream_of == A.cur && !*sx_textbox_get(A.input)) {
            sx_textbox_set(A.input, chat_text(chat, you));
            sx_textbox_cursor_end(A.input);
            chat_remove(chat, you);
        }
    }
    if (!empty && news_on(A.stream_of) && !has_read())     /* slynxnews on & no page read: seen at once */
        chat_add(chat, CHAT_INFO, _("Read: nothing"));
    if (error) {
        chat_add(chat, CHAT_NOTE, error);
        tell("%s", error);
    }
    if (*PIC_LOST) {                /* a picture of yours didn't go along (user_content) */
        char m[300];
        snprintf(m, sizeof m, _("The model didn't get the picture: %s can't be read."), PIC_LOST);
        chat_add(chat, CHAT_NOTE, m);
        *PIC_LOST = 0;
    }
    llama_used();                   /* and from the end of the answer */
    if (A.stream_of >= 0 && A.stream_of < A.np) {  /* the chat as it is now into its file */
        history_save(&A.p[A.stream_of], A.files[A.stream_of], chat, A.tools[A.stream_of]);
        history_nothing_left(&A.p[A.stream_of], A.files[A.stream_of], chat, 0);    /* your words went back: no chat of it */
    }
    if (!error && A.stream_of == A.cur && !chat_at_end(chat)) {     /* you had scrolled up */
        face_badge(A.portrait, 1);
        if (!A.badge_timer)
            A.badge_timer = sx_after(A.app, 300, badge_watch, NULL);
    }
    web_forget();                   /* what it read: this answer's only */
    int said = !error && !stopped && A.stream_of >= 0 && A.stream_of < A.np && A.answer < chat_count(chat) &&
               chat_who(chat, A.answer) == CHAT_MODEL && *chat_text(chat, A.answer);
    show_chosen();
    set_busy(0);
    check_model();
    if (said && !painted && (A.tools[A.stream_of] & TOOL_PICTURES))   /* Pictures on: one for it, then the voice */
        picture_after(A.stream_of, A.answer);
    else if (said)
        voice_after(A.stream_of, A.answer);
}

/* Voice on: an answer read aloud by itself (after its picture, when it gets one) */
/* the answer's steps are done (its picture, its voice made, not yet heard): the chat model back, when one of them made it
 * step aside on this machine's GPU and you didn't stop it yourself; the next message doesn't wait */
static void model_back(void)
{
    if (!A.bring_back)
        return;
    if (llama_running(NULL, 0) || app_starting() || !A.np || !A.chosen)
        return;                         /* still there, or coming */
    A.bring_back = 0;
    char m[300];
    tell(_("The chat model back on: %s"), A.p[A.cur].name);
    app_start_for(&A.p[A.cur], m, sizeof m);
}

static void voice_after(int who, int i)
{
    SxWidget *chat = A.chats[who];
    if ((A.tools[who] & TOOL_VOICE) && *A.p[who].voice && i < chat_count(chat) && chat_who(chat, i) == CHAT_MODEL)
        speak(who, chat, i, 0);
    else
        model_back();                   /* no voice: after the picture */
}

/* ---- Pictures on: a picture for each answer, and the persona calls make_picture for it (aitools.c
 * PICTURES_HINT). An answer without that call: it's made to call it then, in its chat, with no words of ours.
 * AIcoveSX paints it (aitools.c: the persona's image server, else Defaults, else one that answers; none: a
 * line under the answer says so), then the voice ---- */
static int paints(int who)
{
    return (A.tools[who] & TOOL_PICTURES) && !A.no_calls;       /* a model that can't call tools: none */
}

/* what message i was made with (chat.json's "made"): key set to val (taken) */
static void made_put(SxWidget *chat, int i, const char *key, SxJson *val)
{
    const char *had = chat_made(chat, i);
    SxJson *m = *had ? sx_json_parse(had, (size_t) -1, NULL) : NULL;
    if (!sx_json_is(m, SX_JSON_OBJECT)) {
        sx_json_free(m);
        m = sx_json_new_object();
    }
    sx_json_set(m, key, val);
    char *t = sx_json_write(m, 0);
    chat_made_set(chat, i, t);
    free(t);
    sx_json_free(m);
}

/* the seed of an answer's last sound (its "made"), -1 none */
static long made_seed(SxWidget *chat, int i)
{
    const char *had = chat_made(chat, i);
    SxJson *m = *had ? sx_json_parse(had, (size_t) -1, NULL) : NULL;
    long seed = (long) sx_json_int(sx_json_get(sx_json_get(m, "sound"), "seed"), -1);
    sx_json_free(m);
    return seed;
}

/* mails were read in this chat (tool_done, jobs.c): what they say may stand in its answers from then on */
static int mails_in(SxWidget *chat)
{
    for (int i = 0; i < chat_count(chat); i++)
        if (strstr(chat_made(chat, i), "\"mails\""))
            return 1;
    return 0;
}

/* Web may be on here: never for one that reads your mails (what a stranger wrote to you could send it somewhere), nor in a
 * chat where it has read them, also when it may no longer */
static int web_may(int who) { return A.p[who].mail <= 0 && !mails_in(A.chats[who]); }
static int web_on(int who) { return (A.tools[who] & TOOL_WEB) && web_may(who); }

/* it reads slynxnews: its switch is on in its chat */
static int news_on(int who) { return (A.tools[who] & TOOL_NEWS) != 0; }

/* it may open pages: Web is on, or slynxnews (then only links it was given: given()) */
static int pages_on(int who) { return web_on(who) || news_on(who); }

/* it searches the web itself: then it opens what it finds, too */
static int searches(int who) { return web_on(who) && aitools_can_search(); }

/* a picture it painted: into its chat, with how it was asked for (where: the note beside it) */
static void picture_into(SxWidget *chat, const char *picture, const char *asked, int me, const char *where)
{
    int k = chat_add(chat, CHAT_PICTURE, picture);
    SxJson *made = sx_json_new_object();
    sx_json_set(made, "asked", sx_json_new_string(asked ? asked : ""));
    sx_json_set(made, "me", sx_json_new_bool(me));
    if (where && *where)
        sx_json_set(made, "where", sx_json_new_string(where));
    made_put(chat, k, "picture", made);
    chat_to_end(chat);
    tell(_("Picture: %s"), picture);
}

/* make_picture's "me" in what it called */
static int picture_me(const SxJson *a)
{
    return sx_json_is(sx_json_get(a, "me"), SX_JSON_BOOL) && sx_json_bool(sx_json_get(a, "me"), 0);
}

static void picture_done(char *result, const char *note, const char *picture, void *data)
{
    (void) data;
    int who = A.pic_of, i = A.pic_answer;
    picture_busy(0);
    set_busy(0);
    if (who < 0 || who >= A.np) {
        free(result);
        return;
    }
    SxWidget *chat = A.chats[who];
    if (note && *note)
        chat_add(chat, CHAT_INFO, note);
    if (picture) {
        picture_into(chat, picture, A.pic_desc, A.pic_me, note);
    } else if (result && *result) {     /* no picture: why, under the answer (not sent to the model) */
        chat_add(chat, CHAT_INFO, result);
        tell("%s", result);
    }
    free(result);
    free(A.pic_desc);
    A.pic_desc = NULL;
    history_save(&A.p[who], A.files[who], chat, A.tools[who]);
    A.pic_of = -1;
    if (A.pic_stopped)                  /* Stop: nothing after it either */
        model_back();
    else
        voice_after(who, i);
}

static void pic_nothing(const char *text, void *data)
{
    (void) text; (void) data;       /* words beside the call: not needed */
}

static void pic_called(const char *calls, void *data)
{
    (void) data;
    free(A.pic_text);
    A.pic_text = strdup(calls);
}

/* it called (or not): painted as it says */
static void pic_written(const char *error, void *data)
{
    (void) data;
    A.pic_stream = NULL;
    int who = A.pic_of;
    SxJson *calls = A.pic_text ? sx_json_parse(A.pic_text, (size_t) -1, NULL) : NULL;
    free(A.pic_text);
    A.pic_text = NULL;
    if (who < 0 || who >= A.np) {
        sx_json_free(calls);
        return;
    }
    const char *args = sx_json_str(sx_json_get(sx_json_get(sx_json_at(calls, 0), "function"), "arguments"));
    SxJson *a = args ? sx_json_parse(args, (size_t) -1, NULL) : NULL;
    const char *d = sx_json_str(sx_json_get(a, "description"));
    if (error || !d || !*d) {
        picture_busy(0);
        set_busy(0);
        chat_add(A.chats[who], CHAT_INFO, A.pic_stopped ? _("Stopped") : _("No picture: the model wrote no description for it."));
        history_save(&A.p[who], A.files[who], A.chats[who], A.tools[who]);
        A.pic_of = -1;
        sx_json_free(a);
        sx_json_free(calls);
        if (A.pic_stopped)
            model_back();
        else
            voice_after(who, A.pic_answer);
        return;
    }
    free(A.pic_desc);
    A.pic_desc = strdup(d);
    A.pic_me = picture_me(a);
    char where[1300];
    chat_folder(who, where, sizeof where);
    aitools_run(A.app, A.p[who].dir, where, A.p[who].lora, "make_picture", args, picture_done, NULL);
    sx_json_free(a);
    sx_json_free(calls);
}

static char *request_for(int who);
static char *request_upto(int who, int end);
static void picture_after(int who, int i)
{
    if (A.no_calls) {
        chat_add(A.chats[who], CHAT_INFO, _("No picture: this model can't call tools."));
        voice_after(who, i);
        return;
    }
    int had = A.tools[who];
    A.tools[who] |= TOOL_PICTURES;          /* asked for in an answer's window: make_picture goes along too */
    char *chat = request_upto(who, i);      /* as for an answer: its prompt, the chat up to this answer */
    A.tools[who] = had;
    SxJson *req = sx_json_parse(chat ? chat : "{}", (size_t) -1, NULL), *m = sx_json_new_object();
    free(chat);
    sx_json_set(m, "role", sx_json_new_string("user"));     /* a turn of yours has to come before its call */
    sx_json_set(m, "content", sx_json_new_string("make_picture"));
    sx_json_push(sx_json_get(req, "messages"), m);
    SxJson *must = sx_json_new_object(), *fn = sx_json_new_object();
    sx_json_set(fn, "name", sx_json_new_string("make_picture"));
    sx_json_set(must, "type", sx_json_new_string("function"));
    sx_json_set(must, "function", fn);
    sx_json_set(req, "tool_choice", must);
    sx_json_set(req, "temperature", sx_json_new_double(0.7));
    sx_json_set(req, "max_tokens", sx_json_new_int(2000));     /* some think all the same: room for it */
    SxJson *kw = sx_json_new_object();      /* a thinking model would spend it all on thinking */
    sx_json_set(kw, "enable_thinking", sx_json_new_bool(0));
    sx_json_set(req, "chat_template_kwargs", kw);
    char *body = sx_json_write(req, 0), *full = body ? ai_request(body) : NULL;
    sx_json_free(req);
    free(body);
    static const StreamCalls calls = { pic_nothing, NULL, pic_written, NULL, pic_called, NULL };
    A.pic_of = who;
    A.pic_stopped = 0;
    A.pic_answer = i;
    free(A.pic_text);
    A.pic_text = NULL;
    picture_busy(1);
    set_busy(1);
    tell(_("%s: a picture for it …"), A.p[who].name);
    A.pic_stream = full ? stream_start(A.app, full, &calls) : NULL;
    free(full);
    if (!A.pic_stream)
        pic_written(_("No model answers."), NULL);
}

/* who's chat's own folder (chats/<when>: its pictures, its sounds): named first when it has no name
 * yet; the chat shows its pictures from there */
static void chat_folder(int who, char *out, size_t n)
{
    if (!*A.files[who])
        history_name_new(&A.p[who], A.files[who]);
    history_chat_dir(&A.p[who], A.files[who], out, n);
    chat_set_dir(A.chats[who], out);
}

/* ---- read aloud (🔊, or by itself with Voice on): one at a time ---- */
static struct {
    SxWidget *chat;                 /* the message being made or spoken, NULL none */
    int i;
    int token;                      /* which time: an old one's end changes nothing */
} SPEAK;

static void speak_off(void)
{
    if (SPEAK.chat) {
        chat_unmark(SPEAK.chat, SPEAK.i, CHAT_A_LISTEN);
        chat_unmark(SPEAK.chat, SPEAK.i, CHAT_A_PLAY);
    }
    SPEAK.chat = NULL;
    SPEAK.token++;
    A.voice_at = A.voice_n = 0;
    show_model();                       /* the ring, the voice's part */
}

/* a sound that is made: its message has its ▶, and what it is in its "made". As soon as it plays, so a Stop or the next
 * answer can't lose it; at the end once more (no player: then only here) */
static void keep_sound(const char *file)
{
    if (!SPEAK.chat)
        return;
    chat_set_sound(SPEAK.chat, SPEAK.i, 1);
    int who = -1;
    for (int k = 0; k < A.np && who < 0; k++)
        if (A.chats[k] == SPEAK.chat)
            who = k;
    if (who >= 0) {
        char where[1300];
        chat_folder(who, where, sizeof where);
        size_t wl = strlen(where);
        char *rec = voice_take_record();    /* a new take: what it was made from (only played: none) */
        SxJson *snd = rec ? sx_json_parse(rec, (size_t) -1, NULL) : NULL;
        free(rec);
        if (snd) {
            sx_json_set(snd, "file", sx_json_new_string(!strncmp(file, where, wl) && file[wl] == '/'
                                                            ? file + wl + 1 : file));
            made_put(SPEAK.chat, SPEAK.i, "sound", snd);
            history_save(&A.p[who], A.files[who], SPEAK.chat, A.tools[who]);
        }
    }
}

static void voice_made(const char *file, void *data)
{
    if ((int) (intptr_t) data == SPEAK.token)
        keep_sound(file);
    model_back();                       /* the voice server is free */
}

/* the voice heard to the end (voice_say plays it itself), stopped (both NULL), or not made (why) */
static void spoken(const char *file, const char *why, void *data)
{
    int token = (int) (intptr_t) data;
    if (token != SPEAK.token) {     /* stopped, or another one since: the sound stays for later */
        show_model();               /* the ring and the voice's part: as it is now */
        if (!voice_say_making() && A.pic_of < 0)
            model_back();           /* stopped while it was made: the chat model all the same */
        return;
    }
    if (!file && why)
        tell("%s", why);
    if (file)
        keep_sound(file);
    speak_off();
    model_back();                       /* not made, or no player: the chat model back if it stepped aside */
}

static void speak_progress(int at, int n, void *data)
{
    if ((int) (intptr_t) data != SPEAK.token)
        return;
    A.voice_at = at;
    A.voice_n = n;
    show_model();
}

static void speak_as(int who, SxWidget *chat, int i, const char *words, const char *mood, long seed);

/* ---- an answer's sound, made before: ▶ plays it (never makes one), shown in millerSX, its path ---- */
static int sound_of(int who, SxWidget *chat, int i, char *out, size_t n)
{
    const Persona *p = &A.p[who];
    char where[1300];
    if (!*p->voice || chat_who(chat, i) != CHAT_MODEL)
        return 0;
    chat_folder(who, where, sizeof where);
    return voice_said(p->dir, where, p->voice, p->voice_mood, p->sound_tags, chat_text(chat, i), out, n);
}

/* which answers have their sound: their ▶ (a chat opened) */
static void mark_sounds(int who, SxWidget *chat)
{
    char have[1400];
    int n = chat_count(chat);
    for (int i = 0; i < n; i++)
        if (chat_who(chat, i) == CHAT_MODEL)
            chat_set_sound(chat, i, sound_of(who, chat, i, have, sizeof have));
}

static void sound_played(void *data)
{
    if ((int) (intptr_t) data == SPEAK.token)
        speak_off();
}

static void play_sound(int who, SxWidget *chat, int i)
{
    if (SPEAK.chat == chat && SPEAK.i == i) {   /* again on the same one: stop */
        voice_say_cancel();
        voice_stop();
        speak_off();
        return;
    }
    voice_say_cancel();
    voice_stop();
    speak_off();
    char have[1400];
    if (!sound_of(who, chat, i, have, sizeof have)) {
        chat_set_sound(chat, i, 0);     /* gone since (deleted, another voice): no ▶ */
        return;
    }
    SPEAK.chat = chat;
    SPEAK.i = i;
    chat_mark(chat, i, CHAT_A_PLAY);
    if (!voice_play(A.app, have, sound_played, (void *) (intptr_t) SPEAK.token)) {
        tell("%s", _("Nothing to play it with: mpv, ffplay or pw-play."));
        speak_off();
    }
}

static void sound_show(int who, SxWidget *chat, int i, int copy)
{
    char have[1400];
    if (!sound_of(who, chat, i, have, sizeof have))
        return;
    if (copy) {
        sx_clip_set(A.app, have, 0);
        tell(_("Copied: %s"), have);
    } else {
        char *argv[] = { "millersx", have, NULL };   /* its folder, the sound picked */
        sx_spawn(argv, NULL);
    }
}

static void speak(int who, SxWidget *chat, int i, int anew)
{
    if (SPEAK.chat == chat && SPEAK.i == i && !anew) {     /* again on the same one: stop */
        voice_say_cancel();
        speak_off();
        return;
    }
    voice_say_cancel();
    speak_off();
    SPEAK.chat = chat;
    SPEAK.i = i;
    chat_mark(chat, i, CHAT_A_LISTEN);
    char have[1400];
    const Persona *p = &A.p[who];
    char where[1300];                   /* its sounds: in the chat's folder */
    chat_folder(who, where, sizeof where);
    if (anew || !voice_said(p->dir, where, p->voice, p->voice_mood, p->sound_tags, chat_text(chat, i), have, sizeof have))
        tell(_("%s: the voice is being made …"), p->name);
    A.voice_at = A.voice_n = 0;
    long was = made_seed(chat, i);      /* again: new dice; its words changed: the seed it had */
    voice_next_seed(anew ? VOICE_SEED_NEW : was >= 0 ? was : VOICE_SEED_VOICE);
    voice_say(A.app, p->dir, where, p->voice, p->voice_mood, p->sound_tags, anew, chat_text(chat, i), spoken,
              speak_progress, (void *) (intptr_t) SPEAK.token);
    show_model();                       /* the ring goes green */
}

/* a new take with its own words and mood (the message window's Voice), kept as the answer's; seed:
 * a number, VOICE_SEED_NEW or VOICE_SEED_VOICE */
static void speak_as(int who, SxWidget *chat, int i, const char *words, const char *mood, long seed)
{
    voice_say_cancel();
    speak_off();
    SPEAK.chat = chat;
    SPEAK.i = i;
    chat_mark(chat, i, CHAT_A_LISTEN);
    const Persona *p = &A.p[who];
    tell(_("%s: the voice is being made …"), p->name);
    A.voice_at = A.voice_n = 0;
    char where[1300];
    chat_folder(who, where, sizeof where);
    voice_next_seed(seed);
    voice_say_as(A.app, p->dir, where, p->voice, p->voice_mood, p->sound_tags, chat_text(chat, i), words, mood, spoken,
                 speak_progress, (void *) (intptr_t) SPEAK.token);
    show_model();
}

/* ---- the message window (an answer's ✎, right-click → Voice text…): Answer · Thinking · Voice ·
 * Picture, what it was made with, each to change and make again ---- */
enum { MW_ANSWER = 1, MW_THINK, MW_VOICE, MW_PIC };
static struct {
    SysDialog *d;
    SysForm *f;
    SxWidget *tabs, *answer, *think, *mood, *vtext, *seed, *pieces, *chat;
    int who, i, pic, open, choosing;
    long id;                        /* the answer's own number: i is where it is now */
} MW;

static void picture_made(const char *dir, const char *picture, const char *why, void *data);

static void mw_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    MW.open = 0;
}

/* the answer is still there (the chat not changed under it) */
static int mw_ok(void)
{
    int i = MW.who >= 0 && MW.who < A.np && MW.chat == A.chats[MW.who] ? chat_find(MW.chat, MW.id) : -1;
    if (i >= 0) {
        if (MW.pic >= 0)
            MW.pic += i - MW.i;
        MW.i = i;
        return 1;
    }
    sys_dialog_status(MW.d, _("That message isn't there any more."));
    return 0;
}

/* an answer of this chat is open in its window: no other one in its place meanwhile */
static int mw_holds(SxWidget *chat)
{
    if (!MW.open || MW.chat != chat || chat_find(chat, MW.id) < 0)
        return 0;
    tell("%s", _("Close the answer's window first."));
    return 1;
}

static void mw_tab(SxWidget *w, void *data)
{
    (void) data;
    form_show_tab(MW.f, sx_tabs_get(w) + 1);
}

/* the answer's and the thinking's text as they opened, or were saved (the other tabs save nothing) */
static char *MW_ANSWER_WAS, *MW_THINK_WAS;

static void mw_kept(void)
{
    free(MW_ANSWER_WAS);
    free(MW_THINK_WAS);
    MW_ANSWER_WAS = strdup(sx_textbox_get(MW.answer));
    MW_THINK_WAS = strdup(sx_textbox_get(MW.think));
}

static int mw_changed(void *data)
{
    (void) data;
    return MW_ANSWER_WAS && MW_THINK_WAS && (strcmp(sx_textbox_get(MW.answer), MW_ANSWER_WAS) ||
                                             strcmp(sx_textbox_get(MW.think), MW_THINK_WAS));
}

static void mw_save_answer(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!mw_ok())
        return;
    chat_set(MW.chat, MW.i, sx_textbox_get(MW.answer));
    history_save(&A.p[MW.who], A.files[MW.who], MW.chat, A.tools[MW.who]);
    sofar_update(MW.who);               /* a covered message changed: the summary goes */
    measure(0);
    sys_dialog_status(MW.d, _("Message changed"));
    free(MW_ANSWER_WAS);
    MW_ANSWER_WAS = strdup(sx_textbox_get(MW.answer));
}

static void mw_save_think(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!mw_ok())
        return;
    chat_think_set(MW.chat, MW.i, sx_textbox_get(MW.think));
    history_save(&A.p[MW.who], A.files[MW.who], MW.chat, A.tools[MW.who]);
    sys_dialog_status(MW.d, _("Thinking changed"));
    free(MW_THINK_WAS);
    MW_THINK_WAS = strdup(sx_textbox_get(MW.think));
}

static void mw_dice(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char t[32];
    snprintf(t, sizeof t, "%ld", 1 + (long) ((unsigned long) time(NULL) * 2654435761UL ^ (unsigned long) rand()) % 999999);
    sx_entry_set(MW.seed, t);
}

static void mw_speak(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!mw_ok())
        return;
    char mood[200], *text = strdup(sx_textbox_get(MW.vtext));
    snprintf(mood, sizeof mood, "%s", sx_entry_get(MW.mood));
    sx_trim(mood);
    if (!text || !*sx_trim(text)) {
        free(text);
        sys_dialog_status(MW.d, _("Nothing to say in it."));
        return;
    }
    const char *sd = sx_entry_get(MW.seed);     /* the seed as it stands; empty: new dice */
    speak_as(MW.who, MW.chat, MW.i, text, mood, *sd ? atol(sd) : VOICE_SEED_NEW);
    free(text);
    sys_dialog_close(MW.d);
}

/* a standard folder of yours (user-dirs.dirs: XDG_MUSIC_DIR …), else ~/sub, else your home */
static void user_dir(const char *key, const char *sub, char *out, size_t n)
{
    const char *home = getenv("HOME");
    char path[1200], line[600];
    snprintf(out, n, "%s", home ? home : "/");
    const char *cfg = getenv("XDG_CONFIG_HOME");
    snprintf(path, sizeof path, "%s/user-dirs.dirs", cfg && *cfg ? cfg : "");
    if (!cfg || !*cfg)
        snprintf(path, sizeof path, "%s/.config/user-dirs.dirs", home ? home : "");
    FILE *f = fopen(path, "re");
    char got[1100] = "";
    while (f && !*got && fgets(line, sizeof line, f)) {
        size_t kl = strlen(key);
        if (strncmp(line, key, kl) || line[kl] != '=')
            continue;
        char *v = line + kl + 1, *e;
        if (*v == '"')
            v++;
        if ((e = strchr(v, '"')) || (e = strchr(v, '\n')))
            *e = 0;
        if (!strncmp(v, "$HOME", 5))
            snprintf(got, sizeof got, "%s%s", home ? home : "", v + 5);
        else
            snprintf(got, sizeof got, "%s", v);
    }
    if (f)
        fclose(f);
    struct stat st;
    if (!*got)
        snprintf(got, sizeof got, "%s/%s", home ? home : "", sub);
    if (stat(got, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(out, n, "%s", got);
}

static void mw_saved(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    char *from = data;
    MW.choosing = 0;
    char to[1300];
    snprintf(to, sizeof to, "%s", code == 0 && out ? out : "");
    to[strcspn(to, "\n")] = 0;
    if (*to) {
        const char *dot = strrchr(from, '.'), *tdot = strrchr(to, '.'), *slash = strrchr(to, '/');
        if (dot && (!tdot || (slash && tdot < slash)))      /* no ending given: the file's own */
            sx_add_ending(to, sizeof to, dot);
        if (persona_copy_file(from, to) == 0)
            tell(_("Saved: %s"), to);
        else
            tell(_("Couldn't save %s."), to);
    }
    free(from);
}

/* the file through millerSX's save window, into key's folder (Music, Pictures), named whose and when */
static void mw_save_file(const char *file, const char *key, const char *sub)
{
    if (MW.choosing)
        return;
    char dir[1100], name[300], when[32];
    user_dir(key, sub, dir, sizeof dir);
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d %H%M", localtime(&now));
    const char *dot = strrchr(file, '.');
    snprintf(name, sizeof name, "%s %s%s", A.p[MW.who].name, when, dot ? dot : "");
    for (char *c = name; *c; c++)
        if (*c == '/')
            *c = '-';
    char *from = strdup(file);
    char *argv[] = { "millersx", "--choose", "save", name, dir, NULL };
    if (from && sx_run_async(A.app, argv, NULL, NULL, SX_RUN_QUIET, mw_saved, from) > 0)
        MW.choosing = 1;
    else {
        free(from);
        sys_dialog_status(MW.d, _("The file chooser didn't start."));
    }
}

static void mw_save_sound(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char have[1400];
    if (!mw_ok())
        return;
    if (!sound_of(MW.who, MW.chat, MW.i, have, sizeof have)) {
        sys_dialog_status(MW.d, _("It has no sound yet: Speak makes one."));
        return;
    }
    mw_save_file(have, "XDG_MUSIC_DIR", "Music");
}

/* the picture made for the answer: its file (in the chat's folder), "" none */
static void mw_picture(char *out, size_t n)
{
    *out = 0;
    if (MW.pic < 0 || MW.pic >= chat_count(MW.chat) || chat_who(MW.chat, MW.pic) != CHAT_PICTURE)
        return;
    char where[1300];
    chat_folder(MW.who, where, sizeof where);
    snprintf(out, n, "%s/%s", where, chat_text(MW.chat, MW.pic));
}

static void mw_save_pic(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char pic[1500];
    if (!mw_ok())
        return;
    mw_picture(pic, sizeof pic);
    if (!*pic) {
        sys_dialog_status(MW.d, _("It has no picture yet: Paint one makes one."));
        return;
    }
    mw_save_file(pic, "XDG_PICTURES_DIR", "Pictures");
}

static void mw_picwin(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!mw_ok() || MW.pic < 0)
        return;
    char where[1300];
    chat_folder(MW.who, where, sizeof where);
    picwin_open(A.p[MW.who].dir, where, *A.p[MW.who].look ? "" : A.p[MW.who].lora, chat_text(MW.chat, MW.pic), picture_made, picture_busy,
                NULL);
}

static void mw_paint(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!mw_ok())
        return;
    if (A.stream || A.pic_of >= 0) {
        sys_dialog_status(MW.d, _("Stop the answer first."));
        return;
    }
    picture_after(MW.who, MW.i);
    sys_dialog_close(MW.d);
}

/* what a take went to the voice server with, to read (its made "sound") */
static char *mw_record(const char *made)
{
    SxJson *m = *made ? sx_json_parse(made, (size_t) -1, NULL) : NULL;
    SxJson *snd = sx_json_get(m, "sound");
    char *out = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&out, &len);
    if (!f) {
        sx_json_free(m);
        return NULL;
    }
    if (!snd)
        fputs(_("No take yet."), f);
    else {
        fprintf(f, _("Seed %lld · %s · %s · %s"), sx_json_int(sx_json_get(snd, "seed"), -1),
                sx_json_str_or(sx_json_get(snd, "how"), ""), sx_json_str_or(sx_json_get(snd, "voice"), ""),
                sx_json_str_or(sx_json_get(snd, "made"), ""));
        fputc('\n', f);
        const char *set = sx_json_str_or(sx_json_get(snd, "settings"), "");
        if (*set) {
            fprintf(f, "%s", _("Settings: "));
            for (const char *c = set; *c; c++)
                if (*c != '\n')
                    fputc(*c, f);
                else if (c[1])
                    fputs(", ", f);
            fputc('\n', f);
        }
        SxJson *ps = sx_json_get(snd, "pieces");
        for (size_t k = 0; k < sx_json_len(ps); k++) {
            SxJson *pc = sx_json_at(ps, k);
            fprintf(f, "\n%zu. (%s) %s\n   %s\n", k + 1, sx_json_str_or(sx_json_get(pc, "volume"), ""),
                    sx_json_str_or(sx_json_get(pc, "sent"), ""), sx_json_str_or(sx_json_get(pc, "reference"), ""));
            const char *add = sx_json_str_or(sx_json_get(pc, "reference_words_added"), "");
            if (*add)
                fprintf(f, _("   and its words: %s"), add), fputc('\n', f);
        }
    }
    fclose(f);
    sx_json_free(m);
    return out;
}

static void mw_open(int who, SxWidget *chat, int i, int tab)
{
    const Persona *p = &A.p[who];
    if (MW.open && sys_dialog_changed(MW.d)) {      /* one is open and not saved: that one first */
        sys_dialog_raise(MW.d);
        sys_dialog_leave(MW.d);
        return;
    }
    if (MW.open)
        sys_dialog_close(MW.d);
    char title[200];
    snprintf(title, sizeof title, _("Message: %s"), p->name);
    MW.d = sys_dialog_new(title, NULL, 570, 495, mw_gone, NULL);
    if (!MW.d)
        return;
    MW.open = 1;
    MW.who = who;
    MW.chat = chat;
    MW.i = i;
    MW.id = chat_id(chat, i);
    MW.pic = -1;                        /* the picture made for it: after it, before the next message */
    for (int k = i + 1; k < chat_count(chat) && chat_who(chat, k) != CHAT_YOU && chat_who(chat, k) != CHAT_MODEL; k++)
        if (chat_who(chat, k) == CHAT_PICTURE)
            MW.pic = k;
    SysForm *f = MW.f = sys_dialog_form(MW.d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    const char *names[] = { _("Answer"), _("Thinking"), _("Voice"), _("Picture") };
    MW.tabs = sx_tabs_new(win, names, 4, tab - 1);
    sx_widget_on_change(MW.tabs, mw_tab, NULL);
    form_wide(f, MW.tabs);              /* on every tab (a dialog has no page header) */
    /* Answer */
    form_tab(f, MW_ANSWER);
    MW.answer = sx_textbox_new(win, chat_text(chat, i), 14);
    sx_textbox_wrap(MW.answer, 1);
    form_grow(f, MW.answer, 195);
    SxWidget *sa = sx_button_new(win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(sa, mw_save_answer, NULL);
    form_line_left(f, &sa, 1);
    /* Thinking */
    form_tab(f, MW_THINK);
    const char *th = chat_think(chat, i);
    if (!*th)
        form_text(f, N_("No thinking"));
    MW.think = sx_textbox_new(win, th, 14);
    sx_textbox_wrap(MW.think, 1);
    form_grow(f, MW.think, 195);
    SxWidget *st = sx_button_new(win, _("Save"), SX_BUTTON_NORMAL);
    sx_widget_on_change(st, mw_save_think, NULL);
    form_line_left(f, &st, 1);
    /* Voice: what the voice gets, the seed, the take's record */
    form_tab(f, MW_VOICE);
    char mood[200] = "";
    char *spoken = *p->voice ? voice_spoken(p->dir, p->voice, p->voice_mood, p->sound_tags, chat_text(chat, i), mood,
                                            sizeof mood) : NULL;
    if (!*p->voice)
        form_text(f, N_("No voice"));
    form_text(f, N_("What the voice gets, cues in square brackets and all: change it, then Speak. The new take is "
                    "kept as the answer's."));
    MW.mood = sx_entry_new(win, mood, _("how it speaks, before every part"));
    form_row(f, _("Mood"), MW.mood);
    MW.vtext = sx_textbox_new(win, spoken ? spoken : "", 7);
    free(spoken);
    sx_textbox_wrap(MW.vtext, 1);
    form_tall(f, MW.vtext, 112.5);
    char seed[32] = "";
    long was = made_seed(chat, i);
    if (was >= 0)
        snprintf(seed, sizeof seed, "%ld", was);
    MW.seed = sx_entry_new(win, seed, _("new dice"));
    sx_entry_digits(MW.seed, 1);
    SxWidget *dice = sx_button_new(win, "", SX_BUTTON_NORMAL);
    sx_button_set_icon(dice, "media-playlist-shuffle", N_("A new seed"));     /* slynx's own, as in Appearance */
    sx_widget_on_change(dice, mw_dice, NULL);
    SxWidget *speak = sx_button_new(win, _("Speak"), SX_BUTTON_ACCENT);
    sx_widget_on_change(speak, mw_speak, NULL);
    SxWidget *ss = sx_button_new(win, _("Save sound…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(ss, mw_save_sound, NULL);
    SxWidget *vrow[] = { MW.seed, dice, speak, ss };
    form_line(f, _("Seed"), vrow, 4);
    char *rec = mw_record(chat_made(chat, i));
    MW.pieces = sx_textbox_new(win, rec ? rec : "", 8);
    free(rec);
    sx_textbox_readonly(MW.pieces, 1);
    sx_textbox_wrap(MW.pieces, 1);
    form_grow(f, MW.pieces, 90);
    /* Picture */
    form_tab(f, MW_PIC);
    const char *made = MW.pic >= 0 ? chat_made(chat, MW.pic) : "";
    SxJson *pm = *made ? sx_json_parse(made, (size_t) -1, NULL) : NULL;
    const char *asked = sx_json_str_or(sx_json_get(sx_json_get(pm, "picture"), "asked"), "");
    if (MW.pic < 0)
        form_text(f, N_("No picture"));
    else {
        form_text(f, N_("The description that went to the image model (Picture window: change it and paint again, "
                        "with its shape, seed and LoRA)."));
        SxWidget *desc = sx_textbox_new(win, asked, 8);
        sx_textbox_readonly(desc, 1);
        sx_textbox_wrap(desc, 1);
        form_grow(f, desc, 120);
    }
    sx_json_free(pm);
    if (MW.pic < 0) {
        SxWidget *paint = sx_button_new(win, _("Paint one"), SX_BUTTON_ACCENT);
        sx_widget_on_change(paint, mw_paint, NULL);
        form_line_left(f, &paint, 1);
    } else {
        SxWidget *pw = sx_button_new(win, _("Picture window…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(pw, mw_picwin, NULL);
        SxWidget *sp = sx_button_new(win, _("Save picture…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(sp, mw_save_pic, NULL);
        SxWidget *prow[] = { pw, sp };
        form_line_left(f, prow, 2);
    }
    form_tab(f, 0);
    form_show_tab(f, tab);
    sys_dialog_ready(MW.d);
    mw_kept();
    sys_dialog_asks(MW.d, mw_changed);
}

/* ---- Remember (right-click a message): its words a line of one of the persona's memories ---- */
static void remember(SxWidget *w, int i, int which, void *data)
{
    (void) data;
    int who = -1;
    for (int k = 0; k < A.np; k++)
        if (A.chats[k] == w)
            who = k;
    if (who < 0 || i < 0 || i >= chat_count(w) || which < 0 || which > N_MEMORY)
        return;
    char *text = md_plain(chat_text(w, i));      /* the words, without markdown's marks */
    if (!text || !*text) {
        free(text);
        return;
    }
    if (which == N_MEMORY) {            /* into this chat's Story so far: the one in force, else one of yours */
        if ((A.stream || A.keeping) && A.stream_of == who) {
            tell("%s", _("Stop the answer first."));
            free(text);
            return;
        }
        for (char *t = text; *t; t++)   /* one line */
            if (*t == '\n')
                *t = ' ';
        sx_trim(text);
        const char *now;
        lc_current(w, &now);
        char *all = NULL;
        if (asprintf(&all, "%s%s%s", now, *now ? "\n" : "", text) >= 0) {
            if (*now)
                lc_set_text(w, all);    /* the one in force, marked as edited by you */
            else
                chat_summary_set(w, all, 0, "", 1);     /* a story of yours, covering no message yet */
            sofar_update(who);
            history_save(&A.p[who], A.files[who], w, A.tools[who]);
            tell("%s", _("Added to this chat's story"));
        }
        free(all);
        free(text);
        return;
    }
    char *old = persona_memory_read(&A.p[who], which);
    size_t ol = old ? strlen(old) : 0, n = ol + strlen(text) + 4;
    char *all = malloc(n);
    if (!all) {
        free(old);
        free(text);
        return;
    }
    snprintf(all, n, "%s", old ? old : "");
    while (ol && (all[ol - 1] == '\n' || all[ol - 1] == ' '))
        all[--ol] = 0;
    if (ol)
        all[ol++] = '\n';
    for (const char *t = text; *t; t++)         /* one memory, one line */
        if (*t != '\n' || (ol && all[ol - 1] != ' '))
            all[ol++] = *t == '\n' ? ' ' : *t;
    while (ol && all[ol - 1] == ' ')
        ol--;
    all[ol++] = '\n';
    all[ol] = 0;
    if (persona_memory_write(&A.p[who], which, all) == 0)
        tell(_("Remembered: %s"), _(MEMORY_NAMES[which]));
    else
        tell("%s", _("Couldn't write the memory."));
    free(all);
    free(old);
    free(text);
}

/* ---- the icons under messages ---- */
typedef struct {
    SysDialog *d;
    SxWidget *text;
    int who, i;                     /* the persona, the message (-1 the summary) */
    long id;                        /* the message's own number; the summary: the chat's first one's */
    char digest[17];                /* the summary: which one it is */
} EditMsg;

static void edit_msg_save(SxWidget *w, void *data)
{
    (void) w;
    EditMsg *e = sys_dialog_data(data);
    int at = e->who < A.np ? chat_find(A.chats[e->who], e->id) : -1;
    const char *digest = NULL;
    if (at >= 0 && e->i == -1 && (!chat_summary(A.chats[e->who], NULL, &digest, NULL) || strcmp(digest ? digest : "", e->digest)))
        at = -1;
    if (at < 0) {                   /* another chat (another answer) opened meanwhile: never into that one */
        sys_dialog_status(e->d, _("That message isn't there any more."));
        return;
    }
    if (e->i == -1) {         /* the summary */
        char *t = strdup(sx_textbox_get(e->text));
        if (t && *sx_trim(t)) {
            lc_set_text(A.chats[e->who], t);
            history_save(&A.p[e->who], A.files[e->who], A.chats[e->who], A.tools[e->who]);
            sofar_update(e->who);
            measure(1);
        }
        free(t);
    } else {
        chat_set(A.chats[e->who], at, sx_textbox_get(e->text));
        history_save(&A.p[e->who], A.files[e->who], A.chats[e->who], A.tools[e->who]);
        sofar_update(e->who);       /* a covered message changed: the summary goes */
        measure(0);
        tell("%s", _("Message changed"));
    }
    sys_dialog_close(e->d);
}

static int chat_busy(int who)          /* an answer, its summary, its tools or its picture on the way there */
{
    return ((A.stream || A.tooling || A.resume || A.keeping) && A.stream_of == who) || A.pic_of == who;
}

static void voice_quiet(SxWidget *w)    /* its messages move: no sound goes on for the wrong one */
{
    if (SPEAK.chat == w) {
        voice_say_cancel();
        voice_stop();
        speak_off();
    }
}

static int written_under(SxWidget *w, int i)   /* you wrote on after message i */
{
    for (i++; i < chat_count(w); i++)
        if (chat_who(w, i) == CHAT_YOU)
            return 1;
    return 0;
}

/* another answer of your message u is shown: saved; the chat stays where it was scrolled to, at its end when
 * that's the last one */
static void answer_shown(int who, SxWidget *w, int u, int offset)
{
    history_save(&A.p[who], A.files[who], w, A.tools[who]);
    mark_sounds(who, w);
    sofar_update(who);              /* each way has its own summary */
    if (written_under(w, u))
        chat_offset_set(w, offset);
    else
        chat_to_end(w);
    measure(1);
}

/* how many answers there are to message u, one after the other: two when the message between them was deleted */
static int answers_at(SxWidget *w, int u)
{
    int n = 0;
    for (int i = u + 1; i < chat_count(w) && chat_who(w, i) != CHAT_YOU; i++)
        n += chat_who(w, i) == CHAT_MODEL;
    return n;
}

/* message i gone: yours; an answer with its pictures, and when it has other ones, with everything written on
 * under it (another one is shown then); one of two in a row: only it */
static void message_delete(int who, SxWidget *w, int i)
{
    voice_quiet(w);
    int u = chat_question(w, i), answer = chat_who(w, i) != CHAT_YOU, offset = chat_offset(w);
    if (answer && answers_at(w, u) < 2 && history_answer_drop(&A.p[who], w, u)) {
        answer_shown(who, w, u, offset);
        return;
    }
    if (answer && chat_who(w, i) == CHAT_PICTURE)   /* an answer that is only pictures: all of them */
        i = u + 1;
    do
        chat_remove(w, i);
    while (answer && i < chat_count(w) && chat_who(w, i) != CHAT_YOU && chat_who(w, i) != CHAT_MODEL);
    history_save(&A.p[who], A.files[who], w, A.tools[who]);
    if (history_nothing_left(&A.p[who], A.files[who], w, 1) == 2)
        tell("%s", _("Nothing left in this chat: it's in the trash, with its story."));
    show_chosen();                  /* a covered message gone: the summary goes (sofar_update) */
}

typedef struct {
    SxWidget *chat;
    long id;
} DelMsg;

static void delete_asked(int button, const char *text, int ticked, void *d)
{
    (void) text; (void) ticked;
    DelMsg *m = d;
    for (int k = 0; button == 1 && k < A.np; k++)
        if (A.chats[k] == m->chat) {    /* the chat may have gone on since */
            int i = chat_find(m->chat, m->id);
            if (i >= 0 && chat_busy(k))
                tell("%s", _("Stop the answer first."));
            else if (i >= 0 && !mw_holds(m->chat))
                message_delete(k, m->chat, i);
            break;
        }
    free(m);
}

static void edit_msg_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
}

/* a line into a file of the persona's folder (best-of.txt, ratings.txt) */
static void persona_note(int who, const char *file, const char *text)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/%s", A.p[who].dir, file);
    FILE *f = fopen(path, "ae");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

/* it answers anew; the answer before is kept, with all that came after it */
static void answer_again(int who, SxWidget *w, int i)
{
    voice_quiet(w);                 /* its voice is another answer's now */
    history_answer_aside(&A.p[who], w, chat_who(w, i) == CHAT_YOU ? i : chat_question(w, i));
    history_save(&A.p[who], A.files[who], w, A.tools[who]);
    sofar_update(who);
    start_answer();
}

/* the model picked for it runs now; you may have gone to another chat meanwhile: then not */
static void again_now(void)
{
    SxWidget *w = A.again_in;
    A.again_in = NULL;
    int i = A.np && w == A.chats[A.cur] ? chat_find(w, A.again_id) : -1, sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (i >= 0 && sel >= 0 && running_index() != sel) {     /* the old one didn't stop, or another is picked by now */
        tell("%s", _("Stopped"));
        return;
    }
    if (i >= 0 && !A.stream && !A.tooling && !A.resume && A.pic_of < 0 && !mw_holds(w))
        answer_again(A.cur, w, i);
}

/* a picture's server, on its way: the status line */
static void picture_says(const char *text)
{
    int who = A.pic_of >= 0 ? A.pic_of : A.tooling ? A.stream_of : -1;
    if (*text)
        tell("%s", text);
    else if (who >= 0 && who < A.np)
        tell(_("%s: a picture for it …"), A.p[who].name);
}

/* the answer's picture: not made, or out of the server's queue */
static void stop_picture(void)
{
    A.pic_stopped = 1;
    if (A.pic_stream)
        stream_stop(A.pic_stream);
    aitools_stop();
    tell("%s", _("Stopping …"));
}

static void msg_action(SxWidget *w, int i, int action, void *data)
{
    (void) data;
    int who = -1;
    for (int k = 0; k < A.np; k++)
        if (A.chats[k] == w)
            who = k;
    if (who >= 0 && i == -1) {      /* the summary's box: edit · drop */
        const char *sum;
        lc_current(w, &sum);
        if (!*sum || ((A.stream || A.keeping) && A.stream_of == who))
            return;
        if (action == CHAT_A_EDIT) {
            EditMsg *e = calloc(1, sizeof *e);
            if (!e)
                return;
            e->who = who;
            e->i = -1;
            e->id = chat_id(w, 0);
            const char *digest = NULL;
            chat_summary(w, NULL, &digest, NULL);
            snprintf(e->digest, sizeof e->digest, "%s", digest ? digest : "");
            e->d = sys_dialog_new(N_("Edit the summary"), NULL, 480, 315, edit_msg_gone, e);
            if (!e->d) {
                free(e);
                return;
            }
            SysForm *f = sys_dialog_form(e->d);
            form_full_width(f);
            e->text = sx_textbox_new(form_window(f), sum, 12);
            sx_textbox_wrap(e->text, 1);
            form_tall(f, e->text, 225);
            sys_dialog_button(e->d, N_("Save"), SX_BUTTON_ACCENT, edit_msg_save);
            sys_dialog_ready(e->d);
            sys_dialog_asks(e->d, NULL);
        } else if (action == CHAT_A_DELETE) {
            static const char *const B[] = { N_("Cancel"), N_("Drop") };
            const char *b[2] = { _(B[0]), _(B[1]) };
            SxAskOpts o = { .danger = 1 };
            char *id = strdup(A.p[who].id);
            if (id)
                sx_ask_full(A.app, A.win, _("Drop the summary"),
                            _("Drop the summary? The persona sees the whole chat again; if it is too long for "
                              "the model, the next message makes a new summary."), b, 2, &o, drop_answer, id);
        }
        return;
    }
    if (who < 0 || i < 0 || i >= chat_count(w))
        return;
    const char *text = chat_text(w, i);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char date[32];
    strftime(date, sizeof date, "%Y-%m-%d", &tm);
    if (action == CHAT_A_COPY) {
        sx_clip_set(A.app, text, 0);
        tell("%s", _("Copied"));
    } else if (action == CHAT_A_EDIT && chat_who(w, i) == CHAT_MODEL) {   /* an answer: its window */
        mw_open(who, w, i, MW_ANSWER);
    } else if (action == CHAT_A_EDIT) {
        EditMsg *e = calloc(1, sizeof *e);
        if (!e)
            return;
        e->who = who;
        e->i = i;
        e->id = chat_id(w, i);
        e->d = sys_dialog_new(N_("Message"), NULL, 480, 315, edit_msg_gone, e);
        if (!e->d) {
            free(e);
            return;
        }
        SysForm *f = sys_dialog_form(e->d);
        form_full_width(f);
        e->text = sx_textbox_new(form_window(f), text, 12);
        sx_textbox_wrap(e->text, 1);
        form_tall(f, e->text, 225);
        sys_dialog_button(e->d, N_("Save"), SX_BUTTON_ACCENT, edit_msg_save);
        sys_dialog_ready(e->d);
        sys_dialog_asks(e->d, NULL);
    } else if (action == CHAT_A_DELETE) {
        if (chat_busy(who)) {
            tell("%s", _("Stop the answer first."));
            return;
        }
        if (mw_holds(w))
            return;
        int you = chat_who(w, i) == CHAT_YOU;
        int u = chat_question(w, i);
        if (you ? *chat_answers(w, i) != 0 : *chat_answers(w, u) && answers_at(w, u) < 2 && written_under(w, i)) {
            DelMsg *m = malloc(sizeof *m);      /* more than it goes: asked first */
            if (!m)
                return;
            *m = (DelMsg) { w, chat_id(w, i) };
            static const char *const B[] = { N_("Cancel"), N_("Delete") };
            const char *b[2] = { _(B[0]), _(B[1]) };
            SxAskOpts o = { .danger = 1 };
            sx_ask_full(A.app, A.win, _("Delete"),
                        you ? _("Delete this message? Its other answers go with it, and everything written under them.")
                            : _("Delete this answer and everything written under it?"), b, 2, &o, delete_asked, m);
            return;
        }
        message_delete(who, w, i);
    } else if (action == CHAT_A_AGAIN) {    /* it answers anew; the answer before is kept, with all that came after it */
        if (A.stream || A.tooling || A.resume || A.pic_of >= 0 || who != A.cur) {
            tell("%s", _("Stop the answer first."));
            return;
        }
        if (mw_holds(w))
            return;
        int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
        if (sel >= 0 && !(*A.running && running_index() == sel)) {  /* another model is picked: it answers, once it runs */
            voice_quiet(w);
            if (!model_wanted())            /* it can't: the answer there stays (the line says why) */
                return;
            tell(_("Waiting for %s"), ename(sel));
            A.pending = 1;
            A.again_in = w;
            A.again_id = chat_id(w, i);
            if (!A.timer) {
                A.ticks = 0;
                wait_again(1000);
            }
            return;
        }
        answer_again(who, w, i);
    } else if (action == CHAT_A_ANSWER_BEFORE || action == CHAT_A_ANSWER_AFTER) {
        if (A.stream || A.tooling || A.resume || A.pic_of >= 0) {
            tell("%s", _("Stop the answer first."));
            return;
        }
        if (mw_holds(w))
            return;
        voice_quiet(w);
        int u = chat_question(w, i), offset = chat_offset(w);
        if (history_answer_show(&A.p[who], w, u, action == CHAT_A_ANSWER_BEFORE ? -1 : 1))
            answer_shown(who, w, u, offset);
    } else if (action == CHAT_A_UP || action == CHAT_A_DOWN) {
        char line[500];             /* counted per model (for later: which model suits it best) */
        snprintf(line, sizeof line, "%s %s %s\n", date, *A.running ? A.running : "?",
                 action == CHAT_A_UP ? "up" : "down");
        persona_note(who, "ratings.txt", line);
        chat_mark(w, i, action);
    } else if (action == CHAT_A_STAR) {     /* kept: into the persona's best of */
        size_t n = strlen(text) + 64;
        char *keep = malloc(n);
        if (keep) {
            snprintf(keep, n, "--- %s\n%s\n\n", date, text);
            persona_note(who, "best-of.txt", keep);
            free(keep);
        }
        chat_mark(w, i, action);
        tell("%s", _("Kept in best-of.txt"));
    } else if (action == CHAT_A_LISTEN) {
        speak(who, w, i, 0);
    } else if (action == CHAT_A_PLAY) {
        play_sound(who, w, i);
    } else if (action == CHAT_A_SHOW_SOUND || action == CHAT_A_COPY_SOUND) {
        sound_show(who, w, i, action == CHAT_A_COPY_SOUND);
    } else if (action == CHAT_A_SAY_AGAIN) {
        speak(who, w, i, 1);
    } else if (action == CHAT_A_VOICE_TEXT) {
        mw_open(who, w, i, MW_VOICE);
    }
}

/* ---- a picture's window (the icon at its corner): made again, the new one into its chat ---- */
static void picture_busy(int on)
{
    if (on)
        close_bar();
    A.painting += on ? 1 : -1;
    if (A.painting < 0)
        A.painting = 0;
    show_model();                   /* the portrait's ring: purple while it paints */
}

static void picture_made(const char *dir, const char *picture, const char *why, void *data)
{
    (void) data;
    if (!picture) {
        tell("%s", why ? why : _("No picture."));
        return;
    }
    for (int i = 0; i < A.np; i++)
        if (!strcmp(A.p[i].dir, dir)) {
            chat_add(A.chats[i], CHAT_PICTURE, picture);
            chat_to_end(A.chats[i]);
            history_save(&A.p[i], A.files[i], A.chats[i], A.tools[i]);
            tell(_("Picture: %s"), picture);
            return;
        }
}

static void picture_icon(SxWidget *w, const char *picture, void *data)
{
    (void) data;
    for (int i = 0; i < A.np; i++)
        if (A.chats[i] == w) {
            char where[1300];
            chat_folder(i, where, sizeof where);
            picwin_open(A.p[i].dir, where, *A.p[i].look ? "" : A.p[i].lora, picture, picture_made, picture_busy, NULL);
            return;
        }
}

/* ---- tools during an answer ---- */
static void next_call(void);
static void fit_then_send(void);
static void on_stats(int tokens, double per_second, int used, void *data);

static void tool_done(char *result, const char *note, const char *picture, void *data)
{
    (void) data;
    SxWidget *chat = A.chats[A.stream_of];
    SxJson *asked = sx_json_get(sx_json_at(A.queue, A.qi), "function");
    const char *tool = sx_json_str(sx_json_get(asked, "name"));
    if (tool && (files_is_tool(tool) || machines_is_tool(tool)))    /* kept with the chat: from now on (looked) */
        made_put(chat, A.answer, "looked", sx_json_new_bool(1));
    if (tool && mail_is_tool(tool) && A.p[A.stream_of].mail > 0)
        made_put(chat, A.answer, "mails", sx_json_new_bool(1));
    if (news_is_tool(tool) && result && news_on(A.stream_of)) {
        SxJson *a = sx_json_parse(sx_json_str_or(sx_json_get(asked, "arguments"), "{}"), (size_t) -1, NULL);
        web_keep("news", sx_json_str(sx_json_get(a, "words")), result);
        sx_json_free(a);
        made_put(chat, A.answer, "search", sx_json_copy(A.web_log));
    }
    if (aitools_is_web(tool) && pages_on(A.stream_of)) {    /* kept with the answer */
        const char *args = sx_json_str(sx_json_get(asked, "arguments"));
        SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
        int page = !strcmp(tool, "read_web_page");
        web_keep(page ? "page" : "query", sx_json_str(sx_json_get(a, page ? "url" : "query")), result);
        sx_json_free(a);
        made_put(chat, A.answer, "search", sx_json_copy(A.web_log));
    }
    int there = 0;                  /* the same page again (its next part): one line for it */
    for (int i = A.answer + 1; note && aitools_is_web(tool) && i < chat_count(chat); i++)
        there |= chat_who(chat, i) == CHAT_INFO && !strcmp(chat_text(chat, i), note);
    if (note && *note) {
        if (!there)
            chat_add(chat, CHAT_INFO, note);
        tell("%s", note);
    }
    if (A.call_paints) {            /* done painting, made or not */
        A.call_paints = 0;
        picture_busy(0);
        if (!picture && result && *result)      /* why there's none, for you too */
            chat_add(chat, CHAT_INFO, result);
    }
    if (picture) {                  /* shown, and kept with the chat */
        const char *args = sx_json_str(sx_json_get(asked, "arguments"));
        SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
        picture_into(chat, picture, sx_json_str(sx_json_get(a, "description")), picture_me(a), note);
        sx_json_free(a);
    }
    SxJson *call = sx_json_at(A.queue, A.qi), *m = sx_json_new_object();
    sx_json_set(m, "role", sx_json_new_string("tool"));
    sx_json_set(m, "tool_call_id", sx_json_new_string(sx_json_str(sx_json_get(call, "id")) ?: "call"));
    sx_json_set(m, "content", sx_json_new_string(result ? result : ""));
    sx_json_push(A.extra, m);
    free(result);
    A.qi++;
    next_call();
}

/* your answer to a write: done (or not), then on with the tools */
static void write_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    tool_done(files_commit(d, button == 1), A.write_note, NULL, NULL);
}

/* the command in the chat's line didn't run (refused, or your no) */
static void not_run_note(void)
{
    size_t l = strlen(A.write_note);
    snprintf(A.write_note + l, sizeof A.write_note - l, " %s", _("(not run)"));
}

/* a machine tool is back (looking, or a command after your answer) */
static void machine_done(char *result, void *data)
{
    (void) data;
    tool_done(result, A.write_note, NULL, NULL);
}

static void mail_done(char *result, const char *note, void *data)
{
    (void) data;
    tool_done(result, note, NULL, NULL);
}

/* your answer to a command on a machine (Stop meanwhile: no) */
static void run_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    int yes = button == 1 && !A.cancel;
    if (!yes)                       /* the chat's line says so */
        not_run_note();
    machines_go(A.app, d, yes, machine_done, NULL);
}

/* ---- an address out of nowhere ----
 * Once it has read your files or a machine in this chat, a web page could have talked it into carrying something out
 * inside an address (https://…/?q=<your text>). One you wrote or the web gave it opens as ever; one it made up
 * itself asks you first. */
static int looked(SxWidget *chat)
{
    for (int i = 0; i < chat_count(chat); i++)
        if (strstr(chat_made(chat, i), "\"looked\""))
            return 1;
    return 0;
}

static int found_in(const char *url, const SxJson *log)    /* what searches and pages gave (web_keep) */
{
    for (size_t i = 0; i < sx_json_len(log); i++)
        if (aitools_url_in(url, sx_json_str(sx_json_get(sx_json_at(log, i), "found"))))
            return 1;
    return 0;
}

static int made_up(SxWidget *chat, const char *url)
{
    if (!*url || found_in(url, A.web_log))
        return 0;
    for (int i = 0; i < N_OPENED; i++)
        if (!strcmp(OPENED[i], url))
            return 0;
    for (int i = 0; i < chat_count(chat); i++) {
        if (chat_who(chat, i) == CHAT_YOU && aitools_url_in(url, chat_text(chat, i)))
            return 0;
        const char *had = chat_made(chat, i);
        SxJson *m = strstr(had, "\"search\"") ? sx_json_parse(had, (size_t) -1, NULL) : NULL;
        int known = found_in(url, sx_json_get(m, "search"));
        sx_json_free(m);
        if (known)
            return 0;
    }
    return 1;
}

static int in_news(const char *url, const SxJson *log)     /* a link slynxnews gave it, not one from inside a page */
{
    for (size_t i = 0; i < sx_json_len(log); i++) {
        const SxJson *o = sx_json_at(log, i);
        if (sx_json_get(o, "news") && aitools_url_in(url, sx_json_str(sx_json_get(o, "found"))))
            return 1;
    }
    return 0;
}

/* without a search of the web a persona opens only what it was given: a link from slynxnews, one of yours */
static int given(SxWidget *chat, const char *url)
{
    if (!*url || in_news(url, A.web_log))
        return *url != 0;
    for (int i = 0; i < chat_count(chat); i++) {
        if (chat_who(chat, i) == CHAT_YOU && aitools_url_in(url, chat_text(chat, i)))
            return 1;
        const char *had = chat_made(chat, i);
        SxJson *m = strstr(had, "\"news\"") ? sx_json_parse(had, (size_t) -1, NULL) : NULL;
        int known = in_news(url, sx_json_get(m, "search"));
        sx_json_free(m);
        if (known)
            return 1;
    }
    return 0;
}

static void news_done(char *result, const char *note, void *data)
{
    (void) data;
    tool_done(result, note, NULL, NULL);
}

static void run_tool(const char *name, const char *args)
{
    char where[1300];                   /* a picture it makes: into the chat's folder */
    chat_folder(A.stream_of, where, sizeof where);
    aitools_run(A.app, A.p[A.stream_of].dir, where, A.p[A.stream_of].lora, name, args, tool_done, NULL);
}

static void address_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    char *args = d, url[2000];
    aitools_page_url(args, url, sizeof url);
    if (button == 1 && !A.cancel) {
        snprintf(OPENED[N_OPENED % 8], sizeof OPENED[0], "%s", url);
        N_OPENED += N_OPENED < 8;
        tell(_("%s: on the web …"), A.p[A.stream_of].name);
        run_tool("read_web_page", args);
    } else {
        tool_done(strdup("The user didn't want that address opened. Use addresses from the user or from web_search."),
                  _("an address, not opened"), NULL, NULL);
    }
    free(args);
}

/* the next tool, or (all done) the model again with what they gave */
/* look_at_picture: the picture into the chat (you see what it looks at), and kept for the message after this
 * round's tool answers; what the tool answers (malloc'd) */
static char *look_at(const char *args)
{
    char path[1400], pic[200] = "", file[1800];
    int who = A.stream_of;
    if (!model_sees())
        return strdup("You can't see pictures.");
    char *no = files_look(&A.p[who], args, path, sizeof path);
    if (no)
        return no;
    save_picture(who, path, "look", pic, sizeof pic);
    if (*pic)
        find_picture(who, pic, file, sizeof file);
    size_t n = 0;
    char *bytes = *pic ? picture_bytes(file, &n) : NULL, *said = NULL;
    if (!bytes)
        return strdup("The picture can't be read.");
    SxJson *m = sx_json_new_object();
    sx_json_set(m, "role", sx_json_new_string("user"));
    sx_json_set(m, "content", picture_parts(picture_type(file), bytes, n, path));
    free(bytes);
    if (!LOOKS)
        LOOKS = sx_json_new_array();
    sx_json_push(LOOKS, m);
    SxWidget *chat = A.chats[who];
    int k = chat_add(chat, CHAT_PICTURE, pic);
    made_put(chat, k, "looked-at", sx_json_new_string(path));
    if (asprintf(&said, "The next message shows %s.", path) < 0)
        said = NULL;
    return said;
}

static void next_call(void)
{
    if (A.cancel) {
        end_answer(NULL);
        return;
    }
    if (A.qi < (int) sx_json_len(A.queue)) {
        SxJson *fn = sx_json_get(sx_json_at(A.queue, A.qi), "function");
        const char *name = sx_json_str(sx_json_get(fn, "name")), *args = sx_json_str(sx_json_get(fn, "arguments"));
        if (files_is_tool(name)) {          /* this machine's files: reading at once, writing after your yes */
            const char *a = args ? args : "{}";
            char *note = files_describe(name, a);
            if (!strcmp(name, "look_at_picture")) {
                size_t had = sx_json_len(LOOKS);
                char *said = look_at(a), line[1500];
                snprintf(line, sizeof line, "%s%s%s", note, sx_json_len(LOOKS) > had ? "" : " ",
                         sx_json_len(LOOKS) > had ? "" : _("(not seen)"));
                free(note);
                tool_done(said, line, NULL, NULL);
                return;
            }
            if (files_is_write(name)) {
                char *answer, *title, *message;
                FilesWrite *fw = files_prepare(&A.p[A.stream_of], name, a, &answer, &title, &message);
                if (!fw) {
                    tool_done(answer, note, NULL, NULL);
                    free(note);
                    return;
                }
                snprintf(A.write_note, sizeof A.write_note, "%s", note);
                free(note);
                static const char *const B[] = { N_("No"), N_("Yes, write it") };
                const char *b[2] = { _(B[0]), _(B[1]) };
                SxAskOpts o = { .calm = 1 };
                sx_ask_full(A.app, A.win, title, message, b, 2, &o, write_answer, fw);
                free(title);
                free(message);
                return;
            }
            tool_done(files_run(&A.p[A.stream_of], name, a), note, NULL, NULL);
            free(note);
            return;
        }
        if (machines_is_tool(name)) {       /* its machines: looking in the background, a command after your yes */
            const char *a = args ? args : "{}";
            char *note = machines_describe(name, a);
            snprintf(A.write_note, sizeof A.write_note, "%s", note);
            free(note);
            if (machines_is_run(name)) {
                char *answer, *title, *message;
                MachinesRun *mr = machines_prepare(&A.p[A.stream_of], a, &answer, &title, &message);
                if (!mr) {
                    not_run_note();
                    tool_done(answer, A.write_note, NULL, NULL);
                    return;
                }
                static const char *const B[] = { N_("No"), N_("Yes, run it") };
                const char *b[2] = { _(B[0]), _(B[1]) };
                SxAskOpts o = { .calm = 1 };
                sx_ask_full(A.app, A.win, title, message, b, 2, &o, run_answer, mr);
                free(title);
                free(message);
                return;
            }
            machines_look(A.app, &A.p[A.stream_of], name, a, machine_done, NULL);
            return;
        }
        if (mail_is_tool(name)) {           /* your mails, only to read: slynxmail does it, in the background */
            if (A.p[A.stream_of].mail <= 0) {
                tool_done(strdup("You may not read the mails."), NULL, NULL, NULL);
                return;
            }
            tell(_("%s: in your mails …"), A.p[A.stream_of].name);
            mail_run(A.app, A.p[A.stream_of].mail, name, args, mail_done, NULL);
            return;
        }
        if (news_is_tool(name)) {           /* the collected news: slynxnews searches its own list */
            if (!news_on(A.stream_of)) {
                tool_done(strdup("You may not read slynxnews."), NULL, NULL, NULL);
                return;
            }
            tell(_("%s: in slynxnews …"), A.p[A.stream_of].name);
            char *old = last_news(A.stream_of);     /* makes room for the new one; a token is about 3.5 bytes */
            int used = meter_used(A.meter) - (old ? (int) (strlen(old) * 2 / 7) : 0);
            free(old);
            news_run(A.app, args, A.n_ctx, used > 0 ? used : 0, news_done, NULL);
            return;
        }
        if (knowledge_is_tool(name)) {      /* its knowledge: here, at once */
            char *result = knowledge_run(&A.p[A.stream_of], name, args ? args : "{}");
            char *note = knowledge_describe(name, args ? args : "{}");
            tool_done(result, note, NULL, NULL);
            free(note);
            return;
        }
        if (aitools_is_web(name)) {
            if (!pages_on(A.stream_of)) {   /* never offered: off is off */
                tool_done(strdup("The web is switched off."), NULL, NULL, NULL);
                return;
            }
            char url[2000] = "";
            if (!strcmp(name, "read_web_page"))
                aitools_page_url(args, url, sizeof url);
            if (!searches(A.stream_of) && !given(A.chats[A.stream_of], url)) {
                tool_done(strdup(!strcmp(name, "read_web_page") && !*url ? "Not a web address." : !*url ? "There is no web search here."
                                       : "Not opened: only links from read_slynxnews or from the user are opened."), NULL, NULL, NULL);
                return;
            }
            if (*url && looked(A.chats[A.stream_of]) && made_up(A.chats[A.stream_of], url)) {
                char *message = NULL, *keep = strdup(args ? args : "{}");
                if (!keep || asprintf(&message, _("%s has read your files or a machine in this chat and made up this "
                                                  "address itself:\n\n%s"), A.p[A.stream_of].name, url) < 0) {
                    free(keep);
                    tool_done(strdup("That address can't be opened now."), NULL, NULL, NULL);
                    return;
                }
                const char *b[2] = { _("No"), _("Yes, open it") };
                SxAskOpts o = { .calm = 1 };
                sx_ask_full(A.app, A.win, _("Open this address?"), message, b, 2, &o, address_answer, keep);
                free(message);
                return;
            }
            tell(_("%s: on the web …"), A.p[A.stream_of].name);
        }
        A.call_paints = 0;
        if (name && !strcmp(name, "make_picture")) {
            if (!(A.tools[A.stream_of] & TOOL_PICTURES)) {  /* never offered: off is off */
                tool_done(strdup("Pictures are switched off."), NULL, NULL, NULL);
                return;
            }
            if (++A.paint_calls > 2)        /* it won't stop calling: it answers without tools */
                A.no_tools = 1;
            if (A.painted) {
                tool_done(strdup("One picture for each answer: this one has its picture."), NULL, NULL, NULL);
                return;
            }
            SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
            const char *desc = sx_json_str(sx_json_get(a, "description"));
            A.painted = A.call_paints = desc && *desc;      /* without a prompt nothing is painted */
            sx_json_free(a);
            if (A.call_paints) {
                picture_busy(1);
                tell(_("%s: a picture for it …"), A.p[A.stream_of].name);
            }
        }
        run_tool(name ? name : "", args ? args : "{}");
        return;
    }
    if (!something_runs() && A.answer_model >= 0) {    /* a helper put the model away (one GPU): back first */
        A.resume = 1;
        tell(_("Starting %s again for the answer"), ename(A.answer_model));
        if (!start_model(A.answer_model)) {
            A.resume = 0;
            A.tooling = 0;
            end_answer(_("No model answers."));
        }
        show_model();
        update_button();
        return;
    }
    sx_json_free(A.queue);
    A.queue = NULL;
    for (size_t i = 0; i < sx_json_len(LOOKS); i++)     /* after all the tools' answers: they stand together */
        sx_json_push(A.extra, sx_json_copy(sx_json_at(LOOKS, i)));
    sx_json_free(LOOKS);
    LOOKS = NULL;
    fit_then_send();
}

/* ---- one answer's tools in the context: no fixed number of rounds. Past LC_TRIGGER the older
 * rounds are summed up (longchat's way, the newest round stays word for word); past LC_LAST with
 * nothing left to sum up, it answers with what it has (a round without tools) ---- */
static void send_now(void)
{
    A.tooling = 0;
    char *req = request_for(A.stream_of);
    static const StreamCalls calls = { on_piece, on_thinking, on_done, on_stats, on_tool_calls, NULL };
    A.stream = req ? stream_start(A.app, req, &calls) : NULL;
    free(req);
    if (!A.stream) {
        end_answer(_("No model answers."));
        return;
    }
    show_model();
}

/* where the newest round starts in A.extra (its assistant message), 0 when there's only one */
static int newest_round(void)
{
    int at = 0;
    for (int i = 0; A.extra && i < (int) sx_json_len(A.extra); i++)
        if (sx_json_get(sx_json_at(A.extra, (size_t) i), "tool_calls"))
            at = i;
    return at;
}

static int FIT_USED, FIT_CTX;       /* the last count: tokens, the context */

static void too_full(void)          /* nothing (more) to sum up and nearly full: one round without tools */
{
    char note[200];
    A.no_tools = 1;
    snprintf(note, sizeof note, _("Context %d%% full: it answers with what it has"), FIT_USED * 100 / FIT_CTX);
    chat_add(A.chats[A.stream_of], CHAT_INFO, note);
    tell("%s", note);
    send_now();
}

static void summed_up(char *summary, const char *why, void *data)
{
    (void) data;
    if (A.cancel) {
        free(summary);
        end_answer(NULL);
        return;
    }
    if (!summary) {                 /* couldn't: as it is, or without tools when nearly full */
        tell(_("Couldn't sum up the tools: %s"), why ? why : "");
        if (FIT_USED > LC_LAST * FIT_CTX)
            too_full();
        else
            send_now();
        return;
    }
    free(A.tool_sum);
    A.tool_sum = summary;
    int from = newest_round();      /* the older rounds out (whole: calls with their answers) */
    SxJson *kept = sx_json_new_array();
    for (int i = from; i < (int) sx_json_len(A.extra); i++) {
        sx_json_push(kept, sx_json_copy(sx_json_at(A.extra, (size_t) i)));
    }
    sx_json_free(A.extra);
    A.extra = kept;
    char note[200];
    snprintf(note, sizeof note, _("Tools so far summed up (%d%% full)"), FIT_USED * 100 / FIT_CTX);
    chat_add(A.chats[A.stream_of], CHAT_INFO, note);
    tell("%s", note);
    fit_then_send();                /* counted again: still too full, then without tools */
}

static void fitted(int tokens, int n_ctx, void *data)
{
    (void) data;
    if (A.cancel) {
        end_answer(NULL);
        return;
    }
    if (tokens < 0 || n_ctx <= 0 || tokens <= LC_TRIGGER * n_ctx) {     /* fits (or can't be counted: as before) */
        send_now();
        return;
    }
    FIT_USED = tokens, FIT_CTX = n_ctx;
    int from = newest_round();
    if (from > 0) {
        char *transcript = lc_tools_transcript(A.extra, 0, from);
        tell("%s", _("Summing up the tools so far …"));
        lc_sum_up(A.app, A.tool_sum ? A.tool_sum : "", transcript ? transcript : "", n_ctx, summed_up, NULL);
        free(transcript);
        return;
    }
    if (tokens > LC_LAST * n_ctx)
        too_full();
    else
        send_now();
}

/* the request as it would go now, counted against the context first */
static void fit_then_send(void)
{
    char *req = request_for(A.stream_of);
    if (!req) {
        end_answer(_("No model answers."));
        return;
    }
    lc_count(A.app, req, fitted, NULL);
    free(req);
}

static void tool_round(void)
{
    SxWidget *chat = A.chats[A.stream_of];
    A.think_gap = A.text_gap = 1;
    SxJson *calls = sx_json_parse(A.calls, (size_t) -1, NULL);
    free(A.calls);
    A.calls = NULL;
    if (!calls || !sx_json_len(calls)) {
        sx_json_free(calls);
        end_answer(NULL);
        return;
    }
    if (!A.extra)
        A.extra = sx_json_new_array();
    SxJson *m = sx_json_new_object();       /* its turn: what it wrote this round, and what it asked for */
    sx_json_set(m, "role", sx_json_new_string("assistant"));
    const char *all = chat_text(chat, A.answer);  /* the earlier rounds' words are in A.extra already: sent
                                                    * again they'd be written again (it took them as lost) */
    size_t had = strlen(all);
    const char *own = all + (A.round_from <= had ? A.round_from : had);
    while (*own == '\n' || *own == ' ')     /* the paragraph put between rounds: not its words */
        own++;
    sx_json_set(m, "content", sx_json_new_string(own));
    A.round_from = had;
    char *t = sx_json_write(calls, 0);
    sx_json_set(m, "tool_calls", t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_array());
    free(t);
    sx_json_push(A.extra, m);
    sx_json_free(A.queue);
    A.queue = calls;
    if (*all)                           /* its words are kept now, not only when the picture or the search is there */
        history_save(&A.p[A.stream_of], A.files[A.stream_of], chat, A.tools[A.stream_of]);
    A.qi = 0;
    A.rounds++;
    A.tooling = 1;
    show_model();
    next_call();
}


/* a style's values over the persona's (as AIcove's chat: 1 Factual, 2 Creative, 3 Story) */
void app_style(SxJson *req, int style)
{
    switch (style) {
    case 1:
        sx_json_set(req, "temperature", sx_json_new_double(0.3));
        sx_json_set(req, "dry_multiplier", sx_json_new_double(0.0));
        sx_json_set(req, "xtc_probability", sx_json_new_double(0.0));
        break;
    case 2:
        sx_json_set(req, "temperature", sx_json_new_double(1.0));
        sx_json_set(req, "min_p", sx_json_new_double(0.05));
        sx_json_set(req, "dry_multiplier", sx_json_new_double(0.8));
        sx_json_set(req, "xtc_probability", sx_json_new_double(0.0));
        break;
    case 3:
        sx_json_set(req, "temperature", sx_json_new_double(1.1));
        sx_json_set(req, "min_p", sx_json_new_double(0.05));
        sx_json_set(req, "dry_multiplier", sx_json_new_double(0.8));
        sx_json_set(req, "xtc_probability", sx_json_new_double(0.5));
        sx_json_set(req, "xtc_threshold", sx_json_new_double(0.1));
        break;
    }
}

/* the prompt, the mode's ("" none), then the memories (titles: persona-settings.txt); malloc'd */
static char *memories_for(const Persona *p, const char *mode);


/* what its last search of slynxnews found, with the links: it stays in sight of the next answers while the switch is on,
 * till it searches again; malloc'd, NULL none. Half of the context at most, in whole entries (as newstool.c) */
static char *last_news(int who)
{
    SxWidget *chat = A.chats[who];
    char *text = NULL;
    if (!news_on(who))
        return NULL;
    for (size_t i = 0; who == A.stream_of && i < sx_json_len(A.web_log); i++)
        if (sx_json_get(sx_json_at(A.web_log, i), "news"))
            return NULL;                /* this answer has searched itself */
    for (int i = chat_count(chat) - 1; i >= 0 && !text; i--) {
        const char *had = chat_made(chat, i);
        SxJson *m = strstr(had, "\"news\"") ? sx_json_parse(had, (size_t) -1, NULL) : NULL;
        const SxJson *log = sx_json_get(m, "search");
        for (size_t k = sx_json_len(log); k-- > 0 && !text;) {
            const char *f = sx_json_str_or(sx_json_get(sx_json_at(log, k), "found"), "");
            if (sx_json_get(sx_json_at(log, k), "news") && strstr(f, "://"))
                text = strdup(f);
        }
        sx_json_free(m);
    }
    size_t most = (size_t) (A.n_ctx > 0 ? A.n_ctx : 8192) * 3 / 2;
    if (text && strlen(text) > most) {
        text[most] = 0;
        char *cut = NULL;
        for (char *p = strstr(text, "\n\n"); p; p = strstr(p + 2, "\n\n"))
            cut = p;
        if (cut)
            *cut = 0;
    }
    return text;
}

/* who's prompt, its memories, its knowledge (as AIcove: the parts with an empty line between) */
static char *prompt_for(int who)
{
    const Persona *p = &A.p[who];
    const char *mode = chat_mode(A.chats[who]);
    char *out = memories_for(p, mode), *known = knowledge_for_prompt(p, A.n_ctx ? A.n_ctx : 8192, 1, &A.look_up);
    /* the voice cues: only with Voice on in this chat, & only for S2 Pro with sound tags (no other voice takes them) */
    int cued = (A.tools[who] & TOOL_VOICE) && *p->voice && p->sound_tags && voice_s2_for(p->dir, NULL);
    char *cues = cued ? voice_cues() : NULL;
    static const char NEWS_LIST[] = "[What your last search of slynxnews found:]";
    char *list = last_news(who);
    char like[700];                     /* to copy into the prompt of a picture it's in */
    persona_like_line(p, like, sizeof like);
    const char *more[] = { known, *p->files ? persona_setting(PS_FILES) : "", cues,    /* knowledge; the file tools' hint; cues */
                           paints(who) ? PICTURES_HINT : "", paints(who) ? like : "", list ? NEWS_LIST : "", list };
    for (int k = 0; k < 7; k++)
        if (out && more[k] && *more[k]) {
            char *both = NULL;
            if (asprintf(&both, "%s%s%s", out, *out ? "\n\n" : "", more[k]) >= 0) {
                free(out);
                out = both;
            }
        }
    free(known);
    free(cues);
    free(list);
    if (out)
        sx_trim(out);
    return out;
}

static char *memories_for(const Persona *p, const char *mode)
{
    char *more = *mode ? persona_mode_read(p->dir, mode) : NULL, *out = NULL;   /* gone meanwhile: none */
    if (more)
        sx_trim(more);
    if (asprintf(&out, "%s%s%s", p->prompt, more && *more && *p->prompt ? "\n\n" : "", more ? more : "") < 0)
        out = NULL;
    free(more);
    if (!out)
        return NULL;
    const char *above = persona_setting(PS_MEMORIES);
    if (!*above)                    /* emptied in the file: no memories go along */
        return out;
    int header = 0;
    for (int m = 0; m < N_MEMORY; m++) {
        char *t = persona_memory_read(p, m);
        const char *title = persona_setting(PS_ABOUT_ME + m);
        if (t && *sx_trim(t)) {
            size_t need = strlen(out) + strlen(t) + strlen(above) + strlen(title) + 8;
            char *more = realloc(out, need);
            if (more) {
                out = more;
                size_t l = strlen(out);
                if (!header)        /* the line saying what follows, once */
                    snprintf(out + l, need - l, "%s%s", l ? "\n\n" : "", above);
                l = strlen(out);
                snprintf(out + l, need - l, "%s%s%s%s", l ? "\n\n" : "", title, *title ? "\n" : "", t);
                header = 1;
            }
        }
        free(t);
    }
    return out;
}




static void on_stats(int tokens, double per_second, int used, void *data)
{
    (void) data;
    (void) used;
    if (A.stream_of >= 0 && A.stream_of < A.np)
        tell(_("%s: %d tokens, %.1f a second"), A.p[A.stream_of].name, tokens, per_second);
}

/* ---- your pictures (as AIcove): with your message, whole, when the model has eyes ---- */
#define SEND_SIDE 1536              /* a picture you send is made at most this big (more costs the model time) */
/* A picture of yours goes along with your message if the model can see; else this note does. */

static int model_sees(void)
{
    int r = running_index();
    if (r < 0)
        return 0;
    return r < A.nl ? *A.l[r].eyes != 0 : A.r[r - A.nl].eyes != 0;
}

static char *b64(const unsigned char *in, size_t n)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *out = malloc(4 * ((n + 2) / 3) + 1), *o = out;
    if (!out)
        return NULL;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned) in[i] << 16 | (i + 1 < n ? (unsigned) in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        *o++ = T[v >> 18 & 63];
        *o++ = T[v >> 12 & 63];
        *o++ = i + 1 < n ? T[v >> 6 & 63] : '=';
        *o++ = i + 2 < n ? T[v & 63] : '=';
    }
    *o = 0;
    return out;
}

/* a message's content: a picture's bytes, then the words */
static SxJson *picture_parts(const char *kind, const char *bytes, size_t n, const char *text)
{
    char *enc = b64((const unsigned char *) bytes, n), *url = NULL;
    if (!enc || asprintf(&url, "data:%s;base64,%s", kind, enc) < 0)
        url = NULL;
    free(enc);
    SxJson *content = sx_json_new_array(), *part = sx_json_new_object(), *iu = sx_json_new_object();
    sx_json_set(iu, "url", sx_json_new_string(url ? url : ""));
    free(url);
    sx_json_set(part, "type", sx_json_new_string("image_url"));
    sx_json_set(part, "image_url", iu);
    sx_json_push(content, part);
    if (*text) {
        part = sx_json_new_object();
        sx_json_set(part, "type", sx_json_new_string("text"));
        sx_json_set(part, "text", sx_json_new_string(text));
        sx_json_push(content, part);
    }
    return content;
}

/* the whole file, malloc'd; NULL: can't be read */
static char *picture_bytes(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rbe");
    char *bytes = NULL;
    *n = 0;
    if (!f)
        return NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len > 0 && fseek(f, 0, SEEK_SET) == 0 && (bytes = malloc((size_t) len)))
        *n = fread(bytes, 1, (size_t) len, f) == (size_t) len ? (size_t) len : 0;
    fclose(f);
    if (!*n) {
        free(bytes);
        bytes = NULL;
    }
    return bytes;
}

static const char *picture_type(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot)
        return NULL;
    if (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"))
        return "image/jpeg";
    if (!strcasecmp(dot, ".png"))
        return "image/png";
    if (!strcasecmp(dot, ".webp"))
        return "image/webp";
    return NULL;
}

/* a picture of yours, by its name in the chat ("pictures/you-….png"): in this chat's folder, else anywhere in
 * the persona's: its own pictures/ (chats from before each had a folder), then every chat's */
static void find_picture(int who, const char *pic, char *out, size_t n)
{
    char folder[1300], chats[1200];
    chat_folder(who, folder, sizeof folder);
    snprintf(out, n, "%s/%s", folder, pic);
    if (access(out, R_OK) == 0 || strstr(pic, ".."))
        return;
    snprintf(out, n, "%s/%s", A.p[who].dir, pic);
    if (access(out, R_OK) == 0)
        return;
    snprintf(chats, sizeof chats, "%s/chats", A.p[who].dir);
    DIR *d = opendir(chats);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(out, n, "%s/%s/%s", chats, e->d_name, pic);
        if (access(out, R_OK) == 0)
            break;
    }
    if (d)
        closedir(d);
}

/* A message of yours as the model gets it: with its picture if the model has eyes. */
static SxJson *user_content(int who, SxWidget *chat, int i, int eyes)
{
    const char *text = chat_text(chat, i), *pic = chat_picture(chat, i);
    if (!pic)
        return sx_json_new_string(text);
    char path[1800];
    find_picture(who, pic, path, sizeof path);
    const char *kind = picture_type(path);
    size_t n = 0;
    char *bytes = eyes && kind ? picture_bytes(path, &n) : NULL;
    if (!n && eyes) {               /* it could see: not told that it can't, and you hear about it */
        free(bytes);
        snprintf(PIC_LOST, sizeof PIC_LOST, "%s", pic);
        char *t = NULL;
        if (asprintf(&t, "%s\n\n(A picture was attached here, but its file can't be read.)", text) < 0)
            return sx_json_new_string(text);
        sx_trim(t);
        SxJson *s = sx_json_new_string(t);
        free(t);
        return s;
    }
    if (!n) {
        free(bytes);
        char *t = NULL;
        if (asprintf(&t, "%s\n\n%s", text, persona_setting(PS_NO_EYES)) < 0)
            return sx_json_new_string(persona_setting(PS_NO_EYES));
        sx_trim(t);
        SxJson *s = sx_json_new_string(t);
        free(t);
        return s;
    }
    SxJson *content = picture_parts(kind, bytes, n, text);
    free(bytes);
    return content;
}

/* Two contents as one: plain text stays text; with pictures, a list of parts. */
static void join_content(SxJson *msg, SxJson *add)
{
    SxJson *was = sx_json_get(msg, "content");
    const char *a = sx_json_str(was), *b = sx_json_str(add);
    if (a && b) {
        char *both = NULL;
        if (*a && *b) {
            if (asprintf(&both, "%s\n\n%s", a, b) < 0)
                both = NULL;
        } else
            both = strdup(*a ? a : b);
        sx_json_set(msg, "content", sx_json_new_string(both ? both : ""));
        free(both);
        sx_json_free(add);
        return;
    }
    SxJson *parts = sx_json_new_array();
    SxJson *two[2] = { was, add };
    for (int k = 0; k < 2; k++) {
        const char *s = sx_json_str(two[k]);
        if (s) {
            SxJson *p = sx_json_new_object();
            sx_json_set(p, "type", sx_json_new_string("text"));
            sx_json_set(p, "text", sx_json_new_string(s));
            sx_json_push(parts, p);
        } else
            for (int i = 0; i < (int) sx_json_len(two[k]); i++)
                sx_json_push(parts, sx_json_copy(sx_json_at(two[k], i)));
    }
    sx_json_free(add);
    sx_json_set(msg, "content", parts);
}

/* the tools that go along: files, machines, knowledge (when it's looked up), web (its switch on); NULL
 * none. make_picture with Pictures on.
 * prompt_for first: it says whether knowledge is looked up */
static SxJson *tools_for(int who)
{
    /* as AIcove: the file tools (its "files:"), knowledge (when looked up), then web, pictures, voice */
    int t = (web_on(who) ? TOOL_WEB : pages_on(who) ? AITOOLS_PAGES : 0) | (paints(who) ? TOOL_PICTURES : 0);
    SxJson *defs = files_tools(A.p[who].files), *parts[5] = { machines_tools(A.p[who].machines, A.p[who].machine_commands),
                                                              A.look_up ? knowledge_tools() : NULL,
                                                              A.no_calls ? NULL : aitools_defs(t), mail_tools(A.p[who].mail),
                                                              A.no_calls ? NULL : news_tools(news_on(who)) };
    SxJson *look = defs && model_sees() ? files_look_tool(A.p[who].files) : NULL;     /* eyes and files: pictures too */
    if (look)
        sx_json_push(defs, look);
    for (int k = 0; k < 5; k++) {
        if (!parts[k])
            continue;
        if (!defs)
            defs = sx_json_new_array();
        for (int i = 0; i < (int) sx_json_len(parts[k]); i++)
            sx_json_push(defs, sx_json_copy(sx_json_at(parts[k], i)));
        sx_json_free(parts[k]);
    }
    return defs;
}

/* in a job's chat, once you write in it yourself */

static char *request_for(int who)
{
    return request_upto(who, -1);
}

/* …the chat up to its answer end only (-1: all of it) */
static char *request_upto(int who, int end)
{
    const Persona *p = &A.p[who];
    SxWidget *chat = A.chats[who];
    SxJson *req = sx_json_new_object(), *msgs = sx_json_new_array();
    char *system = prompt_for(who);
    /* a job's chat you talk on in: its task's rules (how short, what form) were for that one answer */
    int yours = 0;
    for (int k = 0; k < chat_count(chat); k++)
        yours += chat_who(chat, k) == CHAT_YOU;
    if (system && yours > 1 && history_job_run(p, A.files[who])) {
        char *more = NULL;
        if (asprintf(&more, "%s%s%s", system, *system ? "\n\n" : "", persona_setting(PS_JOB)) >= 0) {
            free(system);
            system = more;
        }
    }
    const char *sum;
    int covered = lc_current(chat, &sum);
    if (*sum && system) {           /* the story so far (the older messages summed up), after the prompt */
        size_t need = strlen(system) + strlen(persona_setting(PS_STORY)) + strlen(sum) + 8;
        char *more = realloc(system, need);
        if (more) {
            system = more;
            size_t l = strlen(system);
            snprintf(system + l, need - l, "\n\n%s\n%s", persona_setting(PS_STORY), sum);
            sx_trim(system);
        }
    }
    if (A.tool_sum && who == A.stream_of && system) {     /* this answer's older tools, summed up: after it */
        char *more = NULL;
        if (asprintf(&more, "%s\n\n%s%s%s", system, *sum ? "" : persona_setting(PS_STORY), *sum ? "" : "\n", A.tool_sum) >= 0) {
            free(system);
            system = more;
        }
    }
    if (system && *system) {
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "role", sx_json_new_string("system"));
        sx_json_set(m, "content", sx_json_new_string(system));
        sx_json_push(msgs, m);
    }
    free(system);
    int upto = A.extra && who == A.stream_of ? A.answer : chat_count(chat), last = -1, eyes = model_sees();
    int from = covered ? lc_index(chat, covered) : 0;
    if (end >= 0) {
        upto = end + 1;
        if (from > end)             /* an old one, in the story already: from your message before it */
            for (from = end; from > 0 && chat_who(chat, from) != CHAT_YOU;)
                from--;
    }
    for (int i = from; i < upto; i++) {
        int w = chat_who(chat, i);
        if (w == CHAT_NOTE || w == CHAT_INFO || w == CHAT_PICTURE)
            continue;
        if (w == CHAT_MODEL && !*chat_text(chat, i))   /* an answer that only thought: nothing said */
            continue;
        SxJson *content = w == CHAT_YOU ? user_content(who, chat, i, eyes) : sx_json_new_string(chat_text(chat, i));
        if (w == last) {            /* two from the same side in a row (some models refuse that): one */
            join_content(sx_json_at(msgs, sx_json_len(msgs) - 1), content);
            continue;
        }
        last = w;
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "role", sx_json_new_string(w == CHAT_YOU ? "user" : "assistant"));
        sx_json_set(m, "content", content);
        sx_json_push(msgs, m);
    }
    if (A.web_ctx && who == A.web_for)     /* Web on: what was read first, with your message */
        for (int i = (int) sx_json_len(msgs) - 1; i >= 0; i--) {
            SxJson *m = sx_json_at(msgs, (size_t) i);
            const char *role = sx_json_str(sx_json_get(m, "role"));
            if (role && !strcmp(role, "user")) {
                join_content(m, sx_json_new_string(A.web_ctx));
                break;
            }
        }
    if (A.extra && who == A.stream_of)     /* what the tools gave this answer so far */
        for (int i = 0; i < (int) sx_json_len(A.extra); i++) {
            char *t = sx_json_write(sx_json_at(A.extra, i), 0);
            sx_json_push(msgs, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_object());
            free(t);
        }
    sx_json_set(req, "messages", msgs);
    sx_json_set(req, "stream", sx_json_new_bool(1));
    SxJson *defs = A.no_tools && who == A.stream_of ? NULL : tools_for(who);
    if (defs)
        sx_json_set(req, "tools", defs);
    persona_settings_to(p, A.running, req);
    never_to(req, A.running);       /* the words no persona may use */
    /* the chat's own over the persona's (as AIcove: style, length, thinking) */
    int t = A.tools[who];
    app_style(req, CHAT_STYLE(t));
    static const int LENGTHS[] = { 0, 600, 2000, 6000 };
    if (CHAT_LENGTH(t))
        sx_json_set(req, "max_tokens", sx_json_new_int(LENGTHS[CHAT_LENGTH(t)]));
    if (t & CHAT_THINK_SET) {
        SxJson *kw = sx_json_new_object();
        sx_json_set(kw, "enable_thinking", sx_json_new_bool((t & CHAT_THINK_ON) != 0));
        sx_json_set(req, "chat_template_kwargs", kw);
    }
    char *text = sx_json_write(req, 0);
    sx_json_free(req);
    return text;
}

/* ---- a picture of yours to go with the next message: 📎, pasted or dropped (as AIcove) ---- */
static void attach_show(void)
{
    if (!*A.attach) {
        sx_widget_show(A.attach_lbl, 0);
        sx_window_relayout(A.win);
        return;
    }
    int w = 0, h = 0;
    uint32_t *px = sx_pic_pixels(A.attach, 0, &w, &h);
    free(px);
    const char *name = strrchr(A.attach, '/') ? strrchr(A.attach, '/') + 1 : A.attach;
    char t[600];
    /* TRANSLATORS: the picture's name, its width and height */
    snprintf(t, sizeof t, _("📎 %.200s (%d×%d) goes with your next message · remove"), A.attach_name[0] ? A.attach_name : name, w, h);
    sx_button_set_text(A.attach_lbl, t);
    sx_widget_show(A.attach_lbl, 1);
    sx_window_relayout(A.win);
}

/* path NULL: none; name: what it's called for you (a pasted one has none of its own) */
static void attach(const char *path, const char *name)
{
    if (path) {
        int w = 0, h = 0;
        uint32_t *px = sx_pic_pixels(path, 64, &w, &h);
        if (!px) {
            tell(_("Can't read %s as a picture."), path);
            return;
        }
        free(px);
    }
    if (strstr(A.attach, "/aicovesx-pasted-") && (!path || strcmp(path, A.attach)))
        unlink(A.attach);           /* a pasted one, kept until it went or another came */
    snprintf(A.attach, sizeof A.attach, "%s", path ? path : "");
    snprintf(A.attach_name, sizeof A.attach_name, "%s", name ? name : "");
    attach_show();
    sx_window_focus(A.win, A.input);
}

static void attach_removed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    attach(NULL, NULL);
}

static void attach_chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    A.choosing = 0;
    if (code != 0 || !out)
        return;
    char path[1100];
    snprintf(path, sizeof path, "%s", out);
    sx_trim(path);
    if (*path)
        attach(path, NULL);
}

static void clip_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.choosing)
        return;
    const char *home = getenv("HOME");
    char start[1024];
    struct stat st;
    snprintf(start, sizeof start, "%s/Pictures", home ? home : "");
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(A.app, argv, NULL, NULL, SX_RUN_QUIET, attach_chosen, NULL) >= 0)
        A.choosing = 1;
}

/* a file of these (or a file:// line) that is a picture */
static int picture_path_in(const char *text, char *out, size_t n)
{
    if (!text)
        return 0;
    char line[1100];
    snprintf(line, sizeof line, "%.*s", (int) strcspn(text, "\r\n"), text);
    sx_trim(line);
    const char *p = !strncmp(line, "file://", 7) ? line + 7 : line;
    struct stat st;
    if (*p != '/' || stat(p, &st) != 0 || !S_ISREG(st.st_mode) || !sx_pic_is_picture(p))
        return 0;
    snprintf(out, n, "%s", p);
    return 1;
}

/* Ctrl+V in the field: a picture first, then a picture file, else the text as always */
static void pasted_text(const char *text, void *data)
{
    (void) data;
    char path[1100];
    if (picture_path_in(text, path, sizeof path)) {
        attach(path, NULL);
        return;
    }
    if (A.input->cls->key)          /* the field pastes it itself */
        A.input->cls->key(A.input, XK_v, "", ControlMask);
}

static void pasted_files(const char *files, void *data)
{
    (void) data;
    char path[1100];
    for (const char *at = files; at && *at; at += strcspn(at, "\n"), at += *at == '\n')
        if (picture_path_in(at, path, sizeof path)) {
            attach(path, NULL);
            return;
        }
    sx_clip_get(A.app, pasted_text, NULL);
}

static void pasted_image(const unsigned char *bytes, size_t len, const char *ext, void *data)
{
    (void) data;
    if (!bytes || !len) {
        sx_clip_get_files(A.app, pasted_files, NULL);
        return;
    }
    char tmp[1100];                 /* one file of ours, the next paste takes its place */
    const char *run = getenv("XDG_RUNTIME_DIR"), *home = getenv("HOME");
    if (run && *run && access(run, W_OK) == 0)
        snprintf(tmp, sizeof tmp, "%s/aicovesx-pasted-%d%s", run, (int) getpid(), ext ? ext : ".png");
    else
        snprintf(tmp, sizeof tmp, "%s/.cache/aicovesx-pasted-%d%s", home ? home : "/tmp", (int) getpid(),
                 ext ? ext : ".png");
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!f)
        return;
    int ok = fwrite(bytes, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    if (ok)
        attach(tmp, _("pasted picture"));
}

static void dropped(SxWindow *w, char **paths, int n, void *data)
{
    (void) w;
    (void) data;
    char path[1100];
    for (int i = 0; i < n; i++)
        if (picture_path_in(paths[i], path, sizeof path)) {
            attach(path, NULL);
            return;
        }
}

/* the picture FROM into the chat's pictures/ as PREFIX-<when>, at most SEND_SIDE: its name there ("" failed) */
static void save_picture(int who, const char *from, const char *prefix, char *out, size_t n)
{
    *out = 0;
    char dir[1500], where[1300], base[64], name[96], path[1600];
    chat_folder(who, where, sizeof where);
    snprintf(dir, sizeof dir, "%s/pictures", where);
    sx_mkdirs(dir, 0755);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char when[40];
    strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
    snprintf(base, sizeof base, "%.15s-%s", prefix, when);
    int w = 0, h = 0;
    uint32_t *px = sx_pic_pixels(from, 0, &w, &h);
    if (!px)
        return;
    const char *kind = picture_type(from);
    int keep = kind && w <= SEND_SIDE && h <= SEND_SIDE;     /* small enough: the file as it is */
    const char *ext = keep ? strrchr(from, '.') : ".png";
    for (int k = 1; k < 100; k++) {
        if (k == 1)
            snprintf(name, sizeof name, "%s%s", base, ext);
        else
            snprintf(name, sizeof name, "%s-%d%s", base, k, ext);
        snprintf(path, sizeof path, "%s/%s", dir, name);
        struct stat st;
        if (stat(path, &st) != 0)
            break;
    }
    int ok = 0;
    if (keep) {
        free(px);
        FILE *in = fopen(from, "rbe"), *o = in ? fopen(path, "wbe") : NULL;
        if (in && o) {
            char buf[65536];
            size_t got;
            ok = 1;
            while ((got = fread(buf, 1, sizeof buf, in)) > 0)
                ok = ok && fwrite(buf, 1, got, o) == got;
        }
        if (in)
            fclose(in);
        if (o && fclose(o) != 0)
            ok = 0;
    } else {
        free(px);
        px = sx_pic_pixels(from, SEND_SIDE, &w, &h);
        ok = px && sx_pic_save_png(path, px, w, h, NULL, NULL, 0);     /* 1: written */
        free(px);
    }
    if (ok)
        snprintf(out, n, "pictures/%s", name);
    else
        unlink(path);               /* nothing half written left behind */
}

static void send_message(void)
{
    if (A.keeping) {                /* the older messages being summarised: Stop ends it, no answer */
        lc_cancel();
        return;
    }
    if (A.stream) {                 /* the button says Stop */
        A.stopped = 1;
        stream_stop(A.stream);
        return;
    }
    if (A.resume) {                 /* the model comes back for the answer: it ends now */
        A.resume = 0;
        A.tooling = 0;
        end_answer(NULL);
        return;
    }
    if (A.pic_of >= 0 && !*sx_textbox_get(A.input) && !*A.attach) {  /* (your next words wait for the picture) */
        stop_picture();
        return;
    }
    if (A.tooling) {                /* a tool runs: the answer ends when it's back */
        A.cancel = 1;
        machines_stop();            /* a command on a machine: ended now */
        aitools_stop();             /* a page, a search */
        lc_cancel();                /* and the tools being summed up */
        tell("%s", _("Stopping …"));
        return;
    }
    if (!A.np || !A.chosen)
        return;
    if (!*sx_textbox_get(A.input) && !*A.attach)
        return;
    int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (sel >= 0 && !(*A.running && running_index() == sel)) {     /* its model isn't answering yet */
        if (model_wanted()) {
            if (!A.pending)
                tell(_("Waiting for %s"), ename(sel));
            A.pending = 1;          /* it goes as soon as the model answers */
            A.again_in = NULL;
            if (!A.timer) {
                A.ticks = 0;
                wait_again(1000);
            }
            return;
        }
        if (is_remote(sel) && tool_was_busy)    /* somebody's answer is on the way there: your words wait here */
            return;
    }
    char *text = strdup(sx_textbox_get(A.input));
    if (!text)
        return;
    sx_trim(text);
    if (!*text && !*A.attach) {
        free(text);
        return;
    }
    char pic[200] = "";
    if (*A.attach) {
        save_picture(A.cur, A.attach, "you", pic, sizeof pic);
        if (!*pic) {
            tell("%s", _("Couldn't keep the picture."));
            free(text);
            return;
        }
    }
    SxWidget *chat = A.chats[A.cur];
    int mine = chat_add(chat, CHAT_YOU, text);
    if (*pic)
        chat_set_picture(chat, mine, pic);
    attach(NULL, NULL);
    free(text);
    sx_textbox_set(A.input, "");
    history_save(&A.p[A.cur], A.files[A.cur], chat, A.tools[A.cur]);
    show_chosen();
    sx_window_relayout(A.win);
    start_answer();
}

/* the model answers the chat shown as it is now (after your message, or again) */
static void answer_now(int who);
/* ---- a long chat (longchat.c, as AIcove's summary.py): kept up before each answer ---- */
/* what goes with every request besides the messages: the prompt and memories, the tools */
static char *fixed_for(int who)
{
    char *system = prompt_for(who), *tools = NULL, *out = NULL;
    SxJson *defs = tools_for(who);
    tools = defs ? sx_json_write(defs, 0) : NULL;
    sx_json_free(defs);
    if (asprintf(&out, "%s%s", system ? system : "", tools ? tools : "[]") < 0)
        out = NULL;
    free(system);
    free(tools);
    return out;
}

/* the "So far" box shows while the summary is valid */
static void sofar_update(int who)
{
    if (who < 0 || who >= A.np)
        return;
    const char *text;
    lc_current(A.chats[who], &text);
    chat_sofar(A.chats[who], *text != 0, A.p[who].name);
}

static void keep_say(const char *text, void *data)
{
    (void) data;
    snprintf(A.saying, sizeof A.saying, "%s", text);
    if (*text)
        tell("%s", text);
    show_model();
}

static void keep_done(int changed, const char *error, void *data)
{
    int now = data != NULL;         /* Summarise pressed: no answer after it */
    A.keeping = 0;
    A.tooling = 0;
    int who = A.stream_of;
    if (who < 0 || who >= A.np) {
        set_busy(0);
        return;
    }
    SxWidget *chat = A.chats[who];
    if (changed) {
        history_save(&A.p[who], A.files[who], chat, A.tools[who]);
        sofar_update(who);
    }
    int stopped = error && !strcmp(error, "stopped");
    if (!now && stopped && history_answer_back(chat))      /* stopped before it came: the one before it is back */
        mark_sounds(who, chat);
    if (error && !stopped) {
        /* Never block a chat because summarising failed: it goes on as it is. */
        char note[600];
        snprintf(note, sizeof note, _("Couldn't summarise the older messages (%s)."), error);
        chat_add(chat, CHAT_NOTE, note);
    }
    if (now || stopped) {
        if (stopped)
            tell("%s", _("Stopped"));
        set_busy(0);
        measure(1);
        return;
    }
    answer_now(who);
}

/* the older messages summarised first when the chat has grown past LC_TRIGGER (now: by hand) */
static void keep_up(int who, int now)
{
    char *fixed = fixed_for(who);
    A.stream_of = who;
    snprintf(A.stream_id, sizeof A.stream_id, "%s", A.p[who].id);
    A.keeping = 1;
    A.tooling = 1;                  /* busy: Send says Stop, nothing else starts */
    set_busy(1);
    lc_keep_up(A.app, A.chats[who], fixed ? fixed : "", now, keep_say, keep_done, now ? (void *) 1 : NULL);
    free(fixed);
}

static void start_answer(void)
{
    keep_up(A.cur, 0);
}

/* ---- the meter: how full the context is with the chat shown (measured as keep_up does) ---- */
static void meter_hide(void)
{
    if (A.meter->visible || A.summarise->visible) {
        sx_widget_show(A.meter, 0);
        sx_widget_show(A.summarise, 0);
        sx_window_relayout(A.win);
    }
}

static void measured(int used, int n_ctx, void *data)
{
    char *key = data;
    A.measuring = 0;
    int same = !strcmp(key, A.measured_for);
    free(key);
    if (used < 0) {
        *A.measured_for = 0;
        meter_hide();
        return;
    }
    if (!same) {                    /* the chat changed meanwhile: again */
        measure(0);
        return;
    }
    meter_set(A.meter, used, n_ctx);
    const char *text;
    int covered = lc_current(A.chats[A.cur], &text);
    sx_widget_show(A.meter, 1);
    sx_widget_show(A.summarise, lc_saved(A.chats[A.cur]) - covered >= 4);
    sx_window_relayout(A.win);
}

/* Measured again when the chat, its length or the model changed, or when asked (again) */
static void measure(int again)
{
    if (!A.meter)
        return;
    int sel = n_entries() ? sx_dropdown_get(A.mdrop) : -1;
    if (!A.np || !A.chosen || !*A.running || sel < 0 || running_index() != sel || A.stream || A.tooling ||
        A.keeping || lc_busy()) {
        *A.measured_for = 0;
        meter_hide();
        return;
    }
    const char *text;
    SxWidget *chat = A.chats[A.cur];
    int covered = lc_current(chat, &text);
    char key[400];
    snprintf(key, sizeof key, "%.120s|%d|%d|%d|%zu|%.200s|%d", A.p[A.cur].id, chat_count(chat), lc_saved(chat), covered,
             strlen(text), A.running, A.tools[A.cur]);
    if (A.measuring) {
        if (again)
            *A.measured_for = 0;    /* the answer that comes measures again */
        return;
    }
    if (!strcmp(key, A.measured_for) && !again)
        return;
    snprintf(A.measured_for, sizeof A.measured_for, "%s", key);
    char *fixed = fixed_for(A.cur), *k = strdup(key);
    if (!k) {
        free(fixed);
        return;
    }
    A.measuring = 1;
    lc_usage(A.app, chat, fixed ? fixed : "", measured, k);
    free(fixed);
}

static void summarise_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!A.np || !A.chosen || A.stream || A.tooling || A.keeping || lc_busy())
        return;
    snprintf(A.saying, sizeof A.saying, "%s", _("Summarising the older messages…"));
    keep_up(A.cur, 1);
}

/* the "So far" box: edit it, or drop it (the next message makes a new one if needed) */
static void drop_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    char *id = d;
    int who = index_of(id);
    free(id);
    if (button != 1 || who < 0)
        return;
    chat_summary_set(A.chats[who], NULL, 0, NULL, 0);
    history_save(&A.p[who], A.files[who], A.chats[who], A.tools[who]);
    sofar_update(who);
    measure(1);
}

/* ---- Web on, before the answer: the links in your message opened (aitools.c), what they say goes
 * with it. Without one a model that can call tools starts at once and searches as it likes; for one
 * that can't your message is searched ---- */
static void web_next(int who);

static void web_first(char *result, const char *note, const char *picture, void *data)
{
    (void) picture;
    int who = (int) (intptr_t) data, page = A.web_n > 0;
    A.tooling = 0;
    if (who < 0 || who >= A.np) {
        free(result);
        web_forget();
        set_busy(0);
        return;
    }
    if (note && *note) {
        chat_add(A.chats[who], CHAT_INFO, note);
        tell("%s", note);
    }
    if (A.cancel) {                 /* Stop meanwhile: no answer, your message stays; the answer before it is back */
        A.cancel = 0;
        if (history_answer_back(A.chats[who])) {
            mark_sounds(who, A.chats[who]);
            history_save(&A.p[who], A.files[who], A.chats[who], A.tools[who]);
            sofar_update(who);
        }
        free(result);
        web_forget();
        tell("%s", _("Stopped"));
        set_busy(0);
        measure(1);
        return;
    }
    if (result && *result) {
        char *more = NULL;
        if (asprintf(&more, "%s\n\n%s%s", A.web_ctx ? A.web_ctx : "",
                     page ? "" : "[What a web search for this found:]\n", result) >= 0) {
            free(A.web_ctx);
            A.web_ctx = more;
        }
    }
    if (page)                       /* a search: kept as it was asked for (web_search) */
        web_keep("page", A.web_links[A.web_i], result);
    else
        web_keep("query", A.web_links[0], result);
    free(result);
    A.web_i++;
    /* the next one while there's room: a page is about a third as many tokens as characters (the model
     * can open the rest itself) */
    if (page && A.web_i < A.web_n && strlen(A.web_ctx ? A.web_ctx : "") < (size_t) (A.n_ctx > 0 ? A.n_ctx : 8192)) {
        web_next(who);
        return;
    }
    answer_go(who);
}

/* one call of AIcoveSX's own: web_links[web_i], a page or (web_n 0) what to search */
static void web_next(int who)
{
    int page = A.web_n > 0;
    SxJson *a = sx_json_new_object();
    sx_json_set(a, page ? "url" : "query", sx_json_new_string(A.web_links[A.web_i]));
    char *args = sx_json_write(a, 0), where[1300];
    sx_json_free(a);
    chat_folder(who, where, sizeof where);
    A.web_for = A.stream_of = who;
    snprintf(A.stream_id, sizeof A.stream_id, "%s", A.p[who].id);
    A.cancel = 0;
    A.tooling = 1;                  /* Send says Stop */
    tell(page ? _("%s: opening your link …") : _("%s: searching the web first …"), A.p[who].name);
    set_busy(1);
    aitools_run(A.app, A.p[who].dir, where, A.p[who].lora, page ? "read_web_page" : "web_search", args ? args : "{}",
                web_first, (void *) (intptr_t) who);
    free(args);
}

static void answer_now(int who)
{
    SxWidget *chat = A.chats[who];
    web_forget();
    int you = chat_count(chat) - 1;
    while (you >= 0 && chat_who(chat, you) != CHAT_YOU)
        you--;
    if (pages_on(who) && you >= 0 && *chat_text(chat, you)) {
        int search = A.no_calls && searches(who);
        A.web_n = aitools_links(chat_text(chat, you), A.web_links, (int) (sizeof A.web_links / sizeof A.web_links[0]));
        if (!A.web_n && search) {       /* the first words of yours: a search, not a page */
            snprintf(A.web_links[0], sizeof A.web_links[0], "%.390s", chat_text(chat, you));
            for (char *c = A.web_links[0]; *c; c++)
                if (*c == '\n')
                    *c = ' ';
        }
        if (A.web_n || search) {
            web_next(who);
            return;
        }
    }
    answer_go(who);
}

static void answer_go(int who)
{
    SxWidget *chat = A.chats[who];
    A.round_from = 0;
    char *req = request_for(who);
    A.stream_of = who;
    snprintf(A.stream_id, sizeof A.stream_id, "%s", A.p[who].id);
    A.answer = chat_add(chat, CHAT_MODEL, "");
    A.bring_back = llama_running(NULL, 0) != 0;     /* here: back after its picture and voice if they need */
    SxJson *on = sx_json_new_array();   /* what it's made with: the switches as they are now */
    static const char *const ON[] = { "web", "pictures", "voice", "slynxnews" };
    for (int b = 0; b < 4; b++)
        if (A.tools[who] & TOOL_BITS[b])
            sx_json_push(on, sx_json_new_string(ON[b]));
    made_put(chat, A.answer, "on", on);
    if (A.web_for == who && A.web_log)  /* and what the web gave it, in order */
        made_put(chat, A.answer, "search", sx_json_copy(A.web_log));
    static const StreamCalls calls = { on_piece, on_thinking, on_done, on_stats, on_tool_calls, NULL };
    A.rounds = A.tooling = A.cancel = A.resume = A.painted = A.paint_calls = 0;
    A.answer_model = running_index();
    A.stream = req ? stream_start(A.app, req, &calls) : NULL;
    free(req);
    if (!A.stream) {
        chat_remove(chat, A.answer);
        if (history_answer_back(chat))
            mark_sounds(who, chat);
        chat_add(chat, CHAT_NOTE, _("No model answers."));
        set_busy(0);
        measure(1);
        return;
    }
    tell(_("%s is answering"), A.p[who].name);
    llama_used();                   /* the idle stop counts from here */
    set_busy(1);
    check_model();
}

static void send_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.pic_of >= 0 && !A.stream && !A.tooling)   /* the button says Stop, whatever is in the field */
        stop_picture();
    else
        send_message();
}

static void empty_chat(int i);
static int index_of(const char *id);
static void show_chosen(void);

static void fresh_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!A.np || !A.chosen)
        return;
    if (A.stream && A.stream_of == A.cur) {
        chat_add(A.chats[A.cur], CHAT_NOTE, _("Stop the answer first."));
        return;
    }
    tell(_("New chat with %s"), A.p[A.cur].name);
    empty_chat(A.cur);
}

/* persona i's chat empty, no file: a new one (the one before stays in its file, unless deleted) */
static void empty_chat(int i)
{
    chat_clear(A.chats[i]);
    A.tools[i] = 0;                 /* a new chat: no tools until you switch them on */
    A.files[i][0] = 0;
    chat_set_dir(A.chats[i], A.p[i].dir);     /* no folder yet: named with its first message or picture */
    history_pending_title(A.p[i].id, "");     /* a new one: no title yet */
    if (i != A.cur)
        return;
    if (A.chat_title)
        sx_entry_set(A.chat_title, "");
    badge_off();
    show_chosen();
    sx_window_relayout(A.win);
    sx_window_focus(A.win, A.input);
}

/* 🗑: the open chat into the trash, after a question (a stray click here is easy) */
static void del_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    char *id = d;
    int i = index_of(id);
    if (button == 1 && i >= 0 && *A.files[i]) {
        if (A.stream && A.stream_of == i)
            chat_add(A.chats[i], CHAT_NOTE, _("Stop the answer first."));
        else if (history_trash(&A.p[i], A.files[i]))
            tell("%s", _("Couldn't move the chat to the trash"));
        else {
            tell("%s", _("Chat moved to the trash"));
            empty_chat(i);
        }
    }
    free(id);
}

static void del_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!A.np || !A.chosen || !*A.files[A.cur])
        return;
    if (A.stream && A.stream_of == A.cur) {
        chat_add(A.chats[A.cur], CHAT_NOTE, _("Stop the answer first."));
        return;
    }
    char t[400] = "", text[600];
    history_title(&A.p[A.cur], A.files[A.cur], t, sizeof t);
    if (*t)
        snprintf(text, sizeof text, _("Delete the chat \"%s\"? It goes into the trash."), t);
    else
        snprintf(text, sizeof text, "%s", _("Delete this chat? It goes into the trash."));
    static const char *const B[] = { N_("Cancel"), N_("Delete") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    SxAskOpts o = { .danger = 1 };
    char *id = strdup(A.p[A.cur].id);
    if (id)
        sx_ask_full(A.app, A.win, _("Delete"), text, b, 2, &o, del_answer, id);
}

/* the history window deleted one: if it's open here, this persona starts a new one */
static void history_deleted(const char *id, const char *file)
{
    int i = index_of(id);
    if (i >= 0 && !strcmp(A.files[i], file) && !(A.stream && A.stream_of == i))
        empty_chat(i);
}

/* ---- choosing a persona ---- */
static void load_face(void)
{
    if (A.np && A.chosen)
        face_set(A.portrait, A.p[A.cur].picture, A.p[A.cur].name);
    else
        face_set(A.portrait, NULL, "");
}

/* the persona bar: open to choose, closed for the chat */
static void show_bar(int open)
{
    A.bar = open;
    sx_widget_show(A.list, open);
    sx_widget_show(A.add, open);
    sx_widget_show(A.imp, open);
    sx_widget_show(A.exp, open);
    sx_window_relayout(A.win);
    sx_window_redraw(A.win);
}

static void menu_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    show_bar(!A.bar);
}

/* a saved chat chosen in the history window: into the main window */
static int index_of(const char *id);
static void pick(int i);

static void chat_chosen(const char *id, const char *name)
{
    int i = index_of(id);
    if (i < 0)
        return;
    if (A.stream && A.stream_of == i) {
        chat_add(A.chats[i], CHAT_NOTE, _("Stop the answer first."));
        return;
    }
    char file[CHAT_FILE], where[1300];
    history_resolve(&A.p[i], name, file, sizeof file);     /* an old name: as it is now */
    history_chat_dir(&A.p[i], file, where, sizeof where);
    chat_set_dir(A.chats[i], where);    /* its pictures: from its folder */
    int err = history_load(&A.p[i], file, A.chats[i], &A.tools[i]);
    if (err) {
        char t[400];
        snprintf(t, sizeof t, _("Couldn't open that chat: %s"), strerror(err));
        chat_add(A.chats[i], CHAT_NOTE, t);
        return;
    }
    snprintf(A.files[i], CHAT_FILE, "%s", file);
    mark_sounds(i, A.chats[i]);         /* answers with their sound made: ▶ */
    show_chosen();
    sx_window_relayout(A.win);
    tell(_("Chat opened: %s"), file);
    if (i != A.cur || !A.chosen) {
        pick(i);
        plist_set(A.list, i);
    }
}

static void edit(int i);

static void edit_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np && A.chosen)
        edit(A.cur);
}

/* slynxsys, at AI → Chat: the models, llama-server, where they are */
static void settings_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    char *argv[] = { "slynxsys", "--page", "ai/chat", NULL };
    sx_spawn(argv, NULL);
}

/* Stop all (slynxsys's): an answer on its way ends first, then the model and the helpers go */
static void stopped_all(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    check_model();
}

static void stopall_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (voice_say_busy()) {             /* the voice too: what's made and what plays */
        voice_say_cancel();
        speak_off();
    }
    if (A.stream) {
        A.stopped = 1;
        stream_stop(A.stream);
    }
    if (A.tooling) {
        A.cancel = 1;
        machines_stop();
        aitools_stop();
        lc_cancel();
    }
    if (A.pic_of >= 0)
        stop_picture();
    A.start_next = -1;
    A.starting = -1;
    A.pending = 0;
    A.resume = 0;
    A.bring_back = 0;                   /* stopped by you: nothing comes back by itself */
    char msg[700];
    tools_stop_all(msg, sizeof msg);
    *A.running = 0;
    tell("%s", msg);
    show_model();
    update_button();
    sx_after(A.app, 1500, stopped_all, NULL);
}

static void save_settings(void)
{
    if (*A.files[A.cur])            /* a chat with a file: its settings saved with it at once */
        history_save(&A.p[A.cur], A.files[A.cur], A.chats[A.cur], A.tools[A.cur]);
}

static void tool_clicked(SxWidget *w, void *d)
{
    int k = (int) (intptr_t) d;
    if (!A.np || !A.chosen)
        return;
    if (k == 3)                     /* thinking: the chat's own from now on */
        A.tools[A.cur] = (A.tools[A.cur] & ~CHAT_THINK_ON) | CHAT_THINK_SET | (((Pill *) w)->on ? CHAT_THINK_ON : 0);
    else if (((Pill *) w)->on)
        A.tools[A.cur] |= TOOL_BITS[k > 3 ? 3 : k];
    else
        A.tools[A.cur] &= ~TOOL_BITS[k > 3 ? 3 : k];
    save_settings();
    static const char *const NAMES[] = { N_("Web/links"), N_("Pictures"), N_("Voice"), N_("Thinking"), "slynxnews" };
    tell(((Pill *) w)->on ? _("%s on for this chat") : _("%s off for this chat"), _(NAMES[(int) (intptr_t) d]));
}

static void length_changed(SxWidget *w, void *d)
{
    (void) d;
    if (!A.np || !A.chosen)
        return;
    A.tools[A.cur] = CHAT_WITH_LENGTH(A.tools[A.cur], sx_dropdown_get(w));
    save_settings();
}

static void style_changed(SxWidget *w, void *d)
{
    (void) d;
    if (!A.np || !A.chosen)
        return;
    A.tools[A.cur] = CHAT_WITH_STYLE(A.tools[A.cur], sx_dropdown_get(w));
    save_settings();
}

static void mode_changed(SxWidget *w, void *d)
{
    (void) d;
    if (!A.np || !A.chosen)
        return;
    int k = sx_dropdown_get(w);
    chat_mode_set(A.chats[A.cur], k > 0 && k <= A.n_modes ? A.mode_names[k - 1] : "");
    save_settings();
}

/* the modes of the persona shown, read anew, and the one its chat has */
static void show_modes(void)
{
    const char *items[MODES_MAX + 1] = { _("None") };
    int at = 0;
    A.n_modes = A.np && A.chosen ? persona_modes(A.p[A.cur].dir, A.mode_names, MODES_MAX) : 0;
    for (int i = 0; i < A.n_modes; i++) {
        items[i + 1] = A.mode_names[i];
        if (!strcmp(A.mode_names[i], chat_mode(A.chats[A.cur])))
            at = i + 1;
    }
    sx_dropdown_set_items(A.mode_drop, items, A.n_modes + 1, at);
    sx_widget_show(A.mode_drop, A.n_modes > 0);
}

/* a mode renamed in the persona's window: its open chat goes along (the saved ones: history.c) */
static void mode_renamed(const char *id, const char *from, const char *to)
{
    int i = index_of(id);
    if (i >= 0 && !strcmp(chat_mode(A.chats[i]), from))
        chat_mode_set(A.chats[i], to);
}

static void agent_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    jobs_all_window(A.app, chat_chosen);
}

static void clock_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np && A.chosen)
        jobs_persona_window(A.app, &A.p[A.cur], chat_chosen);
}

static void data_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np && A.chosen)
        history_chat_data(&A.p[A.cur], A.files[A.cur], 1);
}

static void hist_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np && A.chosen)
        history_window(A.app, &A.p[A.cur], chat_chosen);
}

/* thinking for the chat shown: its own, else the persona's */
static int thinks(int who)
{
    int t = A.tools[who];
    if (t & CHAT_THINK_SET)
        return (t & CHAT_THINK_ON) != 0;
    const char *v = settings_get(&A.p[who].set, "thinking");
    return v && !strcasecmp(v, "on");
}

/* chosen or not: what only makes sense with a persona */
static void show_tools(void)
{
    int on = A.np && A.chosen;
    for (int k = 0; k < 5; k++) {
        sx_widget_show(A.tool_btn[k], on && (k || web_may(A.cur)));     /* reads your mails, or has read them here: no web */
        pill_set(A.tool_btn[k], on && (k == 3 ? thinks(A.cur) : (A.tools[A.cur] & TOOL_BITS[k > 3 ? 3 : k]) != 0));
    }
    sx_widget_show(A.len_drop, on);
    sx_widget_show(A.style_drop, on);
    for (int k = 0; k < 2; k++)       /* only when there's a choice */
        if (A.from_drop[k])
            sx_widget_show(A.from_drop[k], on && A.from_n[k] > 1);
    if (on) {
        sx_dropdown_set(A.len_drop, CHAT_LENGTH(A.tools[A.cur]));
        sx_dropdown_set(A.style_drop, CHAT_STYLE(A.tools[A.cur]));
    }
    show_modes();
}

/* the knowledge button: its tip says how much there is and how it's used (as AIcove's) */
static void know_tip(int who)
{
    long tokens = 0;
    int n = knowledge_count(&A.p[who], &tokens);
    char how[500], num[32];
    if (!n)
        snprintf(how, sizeof how, "%s", _("None yet: Add… text, Markdown, PDF, EPUB or Word files in the window this opens."));
    else {
        text_commas((int) tokens, num, sizeof num);
        snprintf(how, sizeof how, _("%d file(s), about %s tokens. Up to a quarter of the model's context goes into every "
                                    "chat as it is; more than that, and the persona looks things up in it."), n, num);
    }
    Icon *i = (Icon *) A.know;
    if (n)
        snprintf(i->tip, sizeof i->tip, _("Knowledge (%d): material this persona works from. %s"), n, how);
    else
        snprintf(i->tip, sizeof i->tip, _("Knowledge: material this persona works from. %s"), how);
}

static void know_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!A.np || !A.chosen)
        return;
    knowledge_window(A.app, &A.p[A.cur], "millersx");     /* its files, Add… (millerSX picks), the trash */
}

static void access_clicked(SxWidget *w, void *d)
{
    (void) w; (void) d;
    editor_access_open();
}

static void never_clicked(SxWidget *w, void *d)
{
    (void) w; (void) d;
    never_window(A.running);
}

static void writing_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    writing_window(A.app);
}


/* the chat's title into its field (not while you type in it) */
static void title_show(void)
{
    if (!A.chat_title)
        return;
    sx_widget_show(A.chat_title, A.np && A.chosen);
    if (!A.np || !A.chosen || A.win->focus == A.chat_title)
        return;
    char t[400] = "";
    if (*A.files[A.cur])
        history_title(&A.p[A.cur], A.files[A.cur], t, sizeof t);
    else
        snprintf(t, sizeof t, "%s", history_pending(A.p[A.cur].id));
    if (strcmp(t, sx_entry_get(A.chat_title)))
        sx_entry_set(A.chat_title, t);
}

static void title_entered(SxWidget *w, void *d)
{
    (void) d;
    if (!A.np || !A.chosen)
        return;
    char t[400];
    snprintf(t, sizeof t, "%s", sx_entry_get(w));
    for (char *c = t; *c; c++)
        if (*c == '\n' || *c == '\t')
            *c = ' ';
    sx_trim(t);
    if (*A.files[A.cur]) {
        if (history_set_title(&A.p[A.cur], A.files[A.cur], t)) {
            tell("%s", _("The title couldn't be saved"));
            return;
        }
    } else {
        history_pending_title(A.p[A.cur].id, t);    /* with its first message */
    }
    tell(*t ? _("Title: %s") : "%s", *t ? t : _("Title removed"));
    sx_window_focus(A.win, A.input);
}

static void show_chosen(void)
{
    show_tools();
    title_show();
    if (A.del)
        sx_widget_show(A.del, A.np && A.chosen && *A.files[A.cur]);
    if (A.np && A.chosen)
        sofar_update(A.cur);
    sx_widget_show(A.hist, A.chosen);
    /* + new chat: only when there's something in this one (a fresh chat needs no new one) */
    int said = 0;
    for (int i = 0; A.np && A.chosen && i < chat_count(A.chats[A.cur]) && !said; i++)
        said = chat_who(A.chats[A.cur], i) != CHAT_NOTE && chat_who(A.chats[A.cur], i) != CHAT_INFO;
    sx_widget_show(A.fresh, said);
    sx_widget_show(A.edit, A.chosen);
    sx_widget_show(A.clock, A.chosen);
    sx_widget_show(A.know, A.chosen);
    if (A.chosen && A.np)
        know_tip(A.cur);
    sx_widget_show(A.mdrop, A.chosen);     /* the model is the persona's: shown with it */
    sx_widget_show(A.mbutton, A.chosen);
    sx_widget_show(A.model, A.chosen);
    sx_widget_disable(A.input, !A.chosen);
    sx_widget_disable(A.send, !A.chosen);
    if (A.clip)                     /* a picture goes to someone */
        sx_widget_show(A.clip, A.chosen);
    if (A.mic)                      /* and so do your words */
        sx_widget_show(A.mic, A.chosen);
    measure(0);
}

static void pick(int i)
{
    if (i < 0 || i >= A.np)
        return;
    sx_widget_show(A.chats[A.cur], 0);
    A.cur = i;
    A.chosen = 1;
    show_chosen();
    sx_widget_show(A.chats[A.cur], 1);
    sx_label_set(A.title, A.p[i].name);
    badge_off();
    load_face();
    load_models();
    ask_machines();
    choose_for_persona();
    show_model();
    update_button();
    sx_window_relayout(A.win);
    sx_window_redraw(A.win);
    sx_window_focus(A.win, A.input);
}

static void list_changed(SxWidget *w, void *d)
{
    (void) d;
    pick(plist_get(w));            /* the bar stays open until a model starts */
    check_model();
}

/* ---- the list read anew (a persona saved, made, copied, deleted): each keeps its chat ---- */
/* the list's rows: names and portraits */
static void list_fill(int selected)
{
    const char **pics = calloc((size_t) (A.np > 0 ? A.np : 1), sizeof *pics);
    for (int i = 0; i < A.np && pics; i++)
        pics[i] = A.p[i].picture;
    plist_set_items(A.list, A.names, pics, A.np, selected);
    free(pics);
}

static int index_of(const char *id)
{
    for (int i = 0; i < A.np; i++)
        if (!strcmp(A.p[i].id, id))
            return i;
    return -1;
}

static void reload(const char *select)
{
    char want[128];
    snprintf(want, sizeof want, "%s", select ? select : A.np ? A.p[A.cur].id : "");
    Persona *np;
    int n = personas_load(&np);
    SxWidget **chats = calloc((size_t) (n ? n : 1), sizeof *chats);
    const char **names = calloc((size_t) (n ? n : 1), sizeof *names);
    char (*files)[CHAT_FILE] = calloc((size_t) (n ? n : 1), sizeof *files);
    int *tools = calloc((size_t) (n ? n : 1), sizeof *tools);
    if (!chats || !names || !files || !tools) {
        free(chats);
        free(names);
        free(files);
        free(tools);
        personas_free(np, n);
        return;
    }
    for (int i = 0; i < n; i++) {
        names[i] = np[i].name;
        int was = index_of(np[i].id);
        if (was >= 0) {
            chats[i] = A.chats[was];
            A.chats[was] = NULL;
            memcpy(files[i], A.files[was], sizeof files[i]);
            tools[i] = A.tools[was];
        } else {
            char empty[300];
            snprintf(empty, sizeof empty, _("Say hello to %s."), np[i].name);
            chats[i] = chat_new(A.win, empty);
        }
        chat_set_dir(chats[i], np[i].dir);
        chat_listen(chats[i], *np[i].voice != 0);
        chat_hide_tags(chats[i], np[i].sound_tags);
        chat_on_picture(chats[i], picture_icon, NULL);
        chat_on_action(chats[i], msg_action, NULL);
        sx_widget_on_change(chats[i], chat_marked, NULL);
        chat_on_remember(chats[i], remember, NULL);
        sx_widget_show(chats[i], 0);
    }
    for (int i = 0; i < A.np; i++)  /* the chats of personas that went */
        if (A.chats[i])
            sx_widget_destroy(A.chats[i]);
    personas_free(A.p, A.np);
    free(A.chats);
    free(A.names);
    free(A.files);
    free(A.tools);
    A.tools = tools;
    A.p = np;
    A.np = n;
    A.chats = chats;
    A.names = names;
    A.files = files;
    if (A.stream)
        A.stream_of = index_of(A.stream_id);
    int cur = index_of(want);
    if (cur < 0)                    /* the chosen one went (deleted): nobody chosen */
        A.chosen = 0;
    A.cur = cur >= 0 ? cur : 0;
    list_fill(A.np && A.chosen ? A.cur : -1);
    if (A.np && A.chosen) {
        sx_widget_show(A.chats[A.cur], 1);
        pick(A.cur);
    } else {
        sx_label_set(A.title, A.np ? _("Choose a persona") : _("No personas"));
        load_face();
        show_chosen();
        show_model();
        sx_window_relayout(A.win);
    }
}

/* a persona dragged to another place in the bar: the order kept (order.txt), the list read anew */
static void list_moved(SxWidget *w, int from, int to, void *d)
{
    (void) w; (void) d;
    if (from < 0 || from >= A.np || to < 0 || to >= A.np)
        return;
    const char **ids = calloc((size_t) A.np, sizeof *ids);
    if (!ids)
        return;
    for (int i = 0, k = 0; i < A.np; i++) {
        if (i == from)
            continue;
        if (k == to)
            ids[k++] = A.p[from].id;
        ids[k++] = A.p[i].id;
    }
    if (to == A.np - 1)
        ids[to] = A.p[from].id;
    if (personas_save_order(ids, A.np))
        tell(_("The order couldn't be saved"));
    free(ids);
    reload(NULL);
}

static void saved(const char *old_id, const char *id)
{
    tell(_("Saved %s"), id);
    /* renamed: its folder too; the chat (and an answer coming) go with it */
    if (strcmp(old_id, id)) {
        int i = index_of(old_id);
        if (i >= 0)
            snprintf(A.p[i].id, sizeof A.p[i].id, "%s", id);
        if (A.stream && !strcmp(A.stream_id, old_id))
            snprintf(A.stream_id, sizeof A.stream_id, "%s", id);
    }
    reload(NULL);
}

/* ---- new, edit, duplicate, delete ---- */
static void edit(int i)
{
    if (i >= 0 && i < A.np)
        editor_open(A.p[i].id, saved);
}

static void row_action(SxWidget *w, int row, int action, void *d)
{
    (void) w;
    (void) action;
    (void) d;
    edit(row);
}

static void say(const char *what, int err)
{
    char t[600];
    snprintf(t, sizeof t, "%s: %s", what, strerror(err));
    if (A.np && A.chosen)
        chat_add(A.chats[A.cur], CHAT_NOTE, t);
    tell("%s", t);
}

static void new_answer(int button, const char *text, void *d)
{
    (void) d;
    char name[128];
    snprintf(name, sizeof name, "%s", text ? text : "");
    sx_trim(name);
    if (button != 1 || !*name)
        return;
    char id[128];
    int err = persona_create(name, id, sizeof id);
    if (err) {
        say(_("Couldn't make the persona"), err);
        return;
    }
    reload(id);
    tell(_("Made %s"), name);
    editor_open(id, saved);
}

static void new_persona(void)
{
    static const char *const B[] = { N_("Cancel"), N_("Make") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    sx_ask_text(A.app, A.win, _("New persona"), _("Its name:"), "", -1, b, 2, new_answer, NULL);
}

static void add_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    new_persona();
}

/* a persona as one zip (share.c): the one chosen out, or one in */
static void share_tell(const char *text)
{
    tell("%s", text);
}

/* a persona's Voices window changed it (its voice renamed): read again, the same one shown */
static void voices_changed(const char *pdir, const char *was, const char *now)
{
    (void) pdir; (void) was; (void) now;
    reload(NULL);
}

/* one of its looks saved, renamed or gone (slynxart): the same, and its window's list */
static void looks_changed(const char *pdir, const char *was, const char *now)
{
    editor_looks_changed(pdir, was, now);
    reload(NULL);
}

/* ---- once: what a persona uses moves into its own folder ----
 * its voice from the shared ~/AIcoveSX/voices into
 * <persona>/voices, its own Mood (voice-mood:) becoming that voice's mood; its LoRA from ~/loras
 * into <persona>/loras (copied in the background: big). The old places stay as they were. */
static void lora_moved(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    char *name = data;
    if (code == 0)
        tell(_("%s is in its persona's folder now"), name);
    free(name);
}

static void move_in(void)
{
    Persona *all = NULL;
    int n = personas_load(&all);
    char od[1100], ld[1100], msg[600];
    voices_old_dir(od, sizeof od);
    loras_old_dir(ld, sizeof ld);
    for (int i = 0; i < n; i++) {
        Persona *p = &all[i];
        int save = 0;
        Voice v;
        if (*p->voice && voice_name_ok(p->voice) && !voice_get(p->dir, p->voice, &v)) {
            char from[1300], to[1300];
            snprintf(from, sizeof from, "%s/%s/clip.wav", od, p->voice);
            if (access(from, R_OK) == 0) {          /* a shared voice: its clip and voice.txt */
                voices_dir(p->dir, to, sizeof to);
                snprintf(to + strlen(to), sizeof to - strlen(to), "/%s/clip.wav", p->voice);
                if (sx_mkdirs_for(to, 0755) == 0 && persona_copy_file(from, to) == 0) {
                    snprintf(from, sizeof from, "%s/%s/voice.txt", od, p->voice);
                    snprintf(to + strlen(to) - 8, 10, "voice.txt");
                    if (access(from, R_OK) == 0)
                        persona_copy_file(from, to);
                }
            }
        }
        if (*p->voice_mood && voice_get(p->dir, p->voice, &v)) {   /* its mood: the voice's now */
            snprintf(v.mood, sizeof v.mood, "%s", p->voice_mood);
            if (voice_store(p->dir, &v, v.name, NULL, msg, sizeof msg)) {
                p->voice_mood[0] = 0;
                save = 1;
            }
        }
        char file[300] = "", from[1400], to[1400];
        sscanf(p->lora, "%299s", file);
        persona_loras_dir(p->dir, to, sizeof to);
        snprintf(to + strlen(to), sizeof to - strlen(to), "/%s", file);
        snprintf(from, sizeof from, "%s/%s", ld, file);
        if (*file && !strchr(file, '/') && access(to, F_OK) != 0 && access(from, R_OK) == 0 &&
            sx_mkdirs_for(to, 0755) == 0) {
            char *argv[] = { "cp", "-n", "--", from, to, NULL };
            char *name = strdup(file);
            if (!name || sx_run_async(A.app, argv, NULL, NULL, SX_RUN_QUIET, lora_moved, name) < 0)
                free(name);
        }
        if (save)
            persona_save(p);
    }
    personas_free(all, n);
}

static void imported(const char *id, void *data)
{
    (void) data;
    reload(id);
    tell(_("%s is here: it can't reach files or machines until you allow it"), A.np && A.chosen ? A.p[A.cur].name : "");
}

static void export_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (A.np && A.chosen)
        share_export_open(&A.p[A.cur]);
    else
        tell(_("Choose a persona first"));
}

static void import_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    share_import_open(A.app, imported, NULL);
}

static void copy_answer(int button, const char *text, void *d)
{
    char *id = d;
    int i = index_of(id);
    free(id);
    char name[128];
    snprintf(name, sizeof name, "%s", text ? text : "");
    sx_trim(name);
    if (button != 1 || !*name || i < 0)
        return;
    char nid[128];
    int err = persona_duplicate(&A.p[i], name, nid, sizeof nid);
    if (err) {
        say(_("Couldn't copy the persona"), err);
        return;
    }
    reload(nid);
}

static void duplicate(int i)
{
    if (i < 0 || i >= A.np)
        return;
    char value[200];
    /* TRANSLATORS: the name a copy of a persona gets first */
    snprintf(value, sizeof value, _("%s (copy)"), A.p[i].name);
    static const char *const B[] = { N_("Cancel"), N_("Copy") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    char *id = strdup(A.p[i].id);
    if (id)
        sx_ask_text(A.app, A.win, _("Duplicate"), _("The copy's name:"), value, -1, b, 2, copy_answer, id);
}

static void delete_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    char *id = d;
    int i = index_of(id);
    if (button == 1 && i >= 0) {
        editor_close(id);
        int err = persona_trash(&A.p[i]);
        if (err)
            say(_("Couldn't move it to the trash"), err);
        else {
            tell(_("Deleted %s (in the trash)"), id);
            reload(i == A.cur ? NULL : A.p[A.cur].id);
        }
    }
    free(id);
}

static void delete(int i)
{
    if (i < 0 || i >= A.np)
        return;
    if (A.stream && !strcmp(A.stream_id, A.p[i].id)) {
        chat_add(A.chats[A.cur], CHAT_NOTE, _("Stop the answer first."));
        return;
    }
    char text[500];
    snprintf(text, sizeof text, _("Delete %s? It goes into the trash."),
             A.p[i].name);
    static const char *const B[] = { N_("Cancel"), N_("Delete") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    SxAskOpts o = { .danger = 1 };
    char *id = strdup(A.p[i].id);
    if (id)
        sx_ask_full(A.app, A.win, _("Delete"), text, b, 2, &o, delete_answer, id);
}

static int MENU_ROW;

static void menu_edit(SxMenu *m, int item, void *d) { (void) m; (void) item; (void) d; edit(MENU_ROW); }
static void menu_copy(SxMenu *m, int item, void *d) { (void) m; (void) item; (void) d; duplicate(MENU_ROW); }
static void menu_delete(SxMenu *m, int item, void *d) { (void) m; (void) item; (void) d; delete(MENU_ROW); }
static void menu_new(SxMenu *m, int item, void *d) { (void) m; (void) item; (void) d; new_persona(); }

static void menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void list_menu(SxWidget *w, int row, void *d)
{
    (void) w;
    (void) d;
    MENU_ROW = row;
    SxMenu *m = sx_menu_new(A.app);
    if (row >= 0 && row < A.np) {
        sx_menu_add(m, _("Edit…"), menu_edit, NULL);
        sx_menu_add(m, _("Duplicate…"), menu_copy, NULL);
        sx_menu_add_separator(m);
        sx_menu_add(m, _("Delete…"), menu_delete, NULL);
    } else {
        sx_menu_add(m, _("New persona…"), menu_new, NULL);
    }
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- the window ---- */
/* words marked in the chat: they're the selection now, not the message field's; its cursor stays there */
static void chat_marked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    size_t from, to;
    if (sx_textbox_selection(A.input, &from, &to))
        sx_textbox_select_bytes(A.input, to, to);
    sx_window_focus(A.win, A.input);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) d;
    size_t from, to;
    if ((state & ControlMask) && (ks == XK_c || ks == XK_C || ks == XK_Insert) && A.np && A.chosen &&
        (!w->focus || (w->focus == A.input && !sx_textbox_selection(A.input, &from, &to))) &&
        chat_copy_marked(A.chats[A.cur]))
        return 1;
    if ((state & ControlMask) && (ks == XK_v || ks == XK_V) && w->focus == A.input && A.np && A.chosen) {
        sx_clip_get_image(A.app, pasted_image, NULL);   /* a picture pasted goes with the message */
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && w->focus == A.input && !(state & (ShiftMask | ControlMask))) {
        if (!A.stream)              /* while an answer comes Enter waits: only Stop or Escape end it */
            send_message();
        return 1;
    }
    if (ks == XK_Escape && A.stream) {
        A.stopped = 1;
        stream_stop(A.stream);
        return 1;
    }
    if (ks == XK_Escape && A.tooling) {
        A.cancel = 1;
        machines_stop();
        aitools_stop();
        lc_cancel();
        return 1;
    }
    if (ks == XK_Escape && A.pic_of >= 0) {
        stop_picture();
        return 1;
    }
    if (ks == XK_Escape && A.bar && A.np && A.chosen) {
        show_bar(0);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_q || ks == XK_Q)) {
        sx_window_close(w);
        return 1;
    }
    return 0;
}

#define PORTRAIT 82.5                /* the portrait, pt */

/* the general bar at the top: its height */
static int top_bar_h(void) { return sx_control_height(A.app); }   /* a menu bar: as tall as a control */

static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!A.send)                    /* sx_window_new lays out before the widgets are made */
        return;
    int p = pad(), ch = sx_control_height(A.app), gh = top_bar_h();
    int lh = log_height(A.log), H = w->h - lh;      /* the strip at the bottom; the rest above it */
    if (H < gh + sx_pt(A.app, 150)) {   /* never so tall that the chat goes */
        log_set_rows(A.log, (w->h - gh - sx_pt(A.app, 150)) / log_row_height(A.log));
        lh = log_height(A.log);
        H = w->h - lh;
    }
    sx_widget_place(A.log, 0, H, w->w, lh);
    sx_widget_place(A.log_grip, 0, H - sx_pt(A.app, 3), w->w, sx_pt(A.app, 6));
    /* the general bar: personas left, slynxsys's AI settings right */
    int bw, bh;                     /* its icons fill it: no padding but their own 2 px */
    {                               /* from the left, each as wide as its icon and word */
        SxWidget *top[] = { A.menu, A.writing, A.agent, A.settings, A.stopall };
        int tx = p - sx_pt(A.app, MENU_PAD);    /* the first icon in line with what's under it */
        if (tx < 0)
            tx = 0;
        for (int i = 0; i < (int) (sizeof top / sizeof top[0]); i++) {
            sx_widget_size(top[i], &bw, &bh);
            sx_widget_place(top[i], tx, 0, bw, gh);
            tx += bw;
        }
    }
    sx_widget_place(A.never, w->w - p - gh, 0, gh, gh);
    sx_widget_place(A.access, w->w - p - 2 * gh - sx_pt(A.app, 4), 0, gh, gh);
    /* the persona list, under the general bar, when it's open */
    int cw = A.bar ? column_w() : 0, x = cw + p, rw = w->w - x - p;
    if (A.bar) {                    /* under the list: + New, then Import… | Export… */
        int lw = column_w() - 2 * p, half = (lw - p) / 2;
        sx_widget_place(A.imp, p, H - p - ch, half, ch);
        sx_widget_place(A.exp, p + half + p, H - p - ch, lw - half - p, ch);
        sx_widget_place(A.add, p, H - 2 * p - 2 * ch, lw, ch);
        sx_widget_place(A.list, p, gh + p, lw, H - gh - 4 * p - 2 * ch);
    }
    /* the persona: the portrait at the right; its name and buttons, its model under them */
    int y0 = gh + p, ps = sx_pt(A.app, PORTRAIT), px = w->w - p - ps;
    sx_widget_place(A.portrait, px, y0, ps, ps);
    int side = px - p;              /* a row ends before the portrait; under it, at the window's edge */
#define ROW_END(y) ((y) < y0 + ps + p / 2 ? side : w->w - p)
    /* 1: its name, the chat's title, its folder */
    int tw, th, data = 0, y = y0;
    if (A.chat_title && A.chat_title->visible)
        data = history_chat_data(&A.p[A.cur], A.files[A.cur], 0);
    sx_widget_size(A.title, &tw, &th);
    int most = side - x - (data ? ch + p : 0);
    if (A.chat_title && A.chat_title->visible && most > sx_pt(A.app, 150))
        most -= sx_pt(A.app, 75);  /* a long name leaves the title its place */
    if (tw > most)
        tw = most > 0 ? most : 0;
    sx_widget_place(A.title, x, y + (ch - th) / 2, tw, th);
    if (A.chat_title && A.chat_title->visible) {
        int cx = x + tw + p, cw = side - cx - (data ? ch + p : 0);
        if (cw > sx_pt(A.app, 315))
            cw = sx_pt(A.app, 315);
        if (cw < 0)
            cw = 0;
        sx_widget_place(A.chat_title, cx, y, cw, ch);
        sx_widget_place(A.data, cx + cw + p, y, ch, ch);
    }
    sx_widget_show(A.data, data);
    /* 2: what there is to do with it; too narrow: on two lines, and when that's not enough only the icons */
    SxWidget *btn[] = { A.edit, A.fresh, A.del, A.hist, A.clock, A.know };
    sx_widget_show(A.del, A.np && A.chosen && *A.files[A.cur]);     /* once the chat has a file */
    for (int bare = 0; A.chosen && bare < 2; bare++) {
        int left = x - sx_pt(A.app, MENU_PAD), tx = left, lines = 1;    /* the first icon in line with the name */
        y = y0 + ch + p / 2;
        for (int i = 0; i < 6; i++) {
            ((Icon *) btn[i])->bare = bare;
            if (!btn[i]->visible)
                continue;
            sx_widget_size(btn[i], &bw, &bh);
            if (bw < ch)
                bw = ch;
            if (tx > left && tx + bw > ROW_END(y))
                tx = left, y += ch, lines++;
            sx_widget_place(btn[i], tx, y, bw, ch);
            tx += bw;
        }
        if (lines <= 2)
            break;
    }
    /* 3: the model: the list, Start, what runs; the context and Summarise at the row's end. Too narrow: what
     * runs, the context and Summarise on a line of their own */
    int my = y + ch + p / 2, mh = sx_font_height(A.app->font_small);
    int dw, dh, mbw, mbh, mw, mh2, smw, smh;
    sx_widget_size(A.mdrop, &dw, &dh);
    if (dw < sx_pt(A.app, 195))
        dw = sx_pt(A.app, 195);
    sx_widget_size(A.mbutton, &mbw, &mbh);
    if (mbw < sx_pt(A.app, 60))
        mbw = sx_pt(A.app, 60);
    if (x + dw + p + mbw > ROW_END(my))
        dw = ROW_END(my) - p - mbw - x;
    if (dw < sx_pt(A.app, 105))
        dw = sx_pt(A.app, 105);
    sx_widget_place(A.mdrop, x, my, dw, ch);
    sx_widget_place(A.mbutton, x + dw + p, my, mbw, ch);
    sx_widget_size(A.meter, &mw, &mh2);
    sx_widget_size(A.summarise, &smw, &smh);
    int lx = x + dw + p + mbw + p, ly = my;
    /* (measured with the two there or not: the chat doesn't jump when they come) */
    if (lx + sx_pt(A.app, 120) + p + mw + p + smw > ROW_END(my)) {
        if (A.meter->visible || A.summarise->visible || A.model_says)
            ly += ch + p;
        lx = x;
    }
    int rx = ROW_END(ly);
    if (A.summarise->visible) {
        rx -= smw;
        sx_widget_place(A.summarise, rx, ly, smw, ch);
        rx -= p;
    }
    if (A.meter->visible) {
        int least = sx_pt(A.app, 60);
        if (mw > rx - lx)
            mw = rx - lx > least ? rx - lx : least;
        rx -= mw;
        sx_widget_place(A.meter, rx, ly + (ch - mh2) / 2, mw, mh2);
        rx -= p;
    }
    sx_widget_place(A.model, lx, ly + (ch - mh) / 2, ly == my && lx == x ? 0 : rx - lx > 0 ? rx - lx : 0, mh);
#undef ROW_END
    int top = ly + ch + p;
    if (top < y0 + ps + p)
        top = y0 + ps + p;
    A.head_y = top;                 /* the line under it all, then the chat (paint) */
    top += sx_pt(A.app, 0.75);
    int iw, ih, sw, sh;
    sx_widget_size(A.input, &iw, &ih);          /* its 3 rows */
    sx_widget_size(A.send, &sw, &sh);
    if (sw < sx_pt(A.app, 67.5))
        sw = sx_pt(A.app, 67.5);
    /* the bottom row: the chat's tools, its length, style and mode left, 🎤 📎 Send right; the field the
     * whole width above it. Not enough room: the tools on lines of their own above the rest, in a tiny
     * window the lists too */
    int ry = H - p - ch, right, cw2, chh;
    sx_widget_size(A.clip, &cw2, &chh);
    sx_widget_size(A.mic, &mw, &mh2);
    right = w->w - p - sw;
    sx_widget_place(A.send, right, ry, sw, ch);
    right -= p + cw2;
    sx_widget_place(A.clip, right, ry + (ch - chh) / 2, cw2, chh);
    right -= p + mw;
    sx_widget_place(A.mic, right, ry + (ch - mh2) / 2, mw, mh2);
    right -= p;                     /* so far the tools and lists may go */
    SxWidget *drop[] = { A.len_drop, A.style_drop, A.mode_drop };
    int drops = A.mode_drop->visible ? 3 : 2, ddw = sx_pt(A.app, 97.5), fw = sx_pt(A.app, 82.5);
    int tool_w[5], tool_h[5], all = 0;
    static const int ROW[5] = { 0, 4, 1, 2, 3 };    /* slynxnews beside Web/links */
    for (int k = 0; k < 5; k++) {   /* Pictures and Voice with where they're made beside them */
        sx_widget_size(A.tool_btn[k], &tool_w[k], &tool_h[k]);
        if (!A.tool_btn[k]->visible)
            continue;
        all += tool_w[k] + p;
        if ((k == 1 || k == 2) && A.from_drop[k - 1]->visible)
            all += fw + p;
    }
    int one = x + all + p + drops * (ddw + p) - p <= right, line = 0, own = 0;
    if (!one) {                     /* the lists narrower, or on a line of their own too */
        int beside = (right - x - (drops - 1) * p) / drops, alone = (rw - (drops - 1) * p) / drops;
        own = beside < sx_pt(A.app, 63);
        int fits = own ? alone : beside;
        ddw = ddw > fits ? fits : ddw;
    }
    for (int pass = 0; pass < 2; pass++) {  /* first how many lines, then placed: the last one at the bottom */
        int tx = x, at = 0, lines = line + 1;
        for (int o = 0; o < 5; o++) {
            int k = ROW[o];
            if (!A.tool_btn[k]->visible)
                continue;
            int from = (k == 1 || k == 2) && A.from_drop[k - 1]->visible, need = tool_w[k] + (from ? p / 2 + fw : 0);
            if (!one && tx > x && tx + need > x + rw)
                tx = x, at++;
            int ty = one ? ry : ry - (lines - at + own) * (ch + p);
            if (pass) {
                sx_widget_place(A.tool_btn[k], tx, ty + (ch - tool_h[k]) / 2, tool_w[k], tool_h[k]);
                if (from)
                    sx_widget_place(A.from_drop[k - 1], tx + tool_w[k] + p / 2, ty, fw, ch);
            }
            tx += tool_w[k] + p + (from ? fw + p : 0);
        }
        line = at;
    }
    for (int i = 0; i < drops; i++)
        sx_widget_place(drop[i], (one ? x + all + p : x) + i * (ddw + p), ry - own * (ch + p), ddw, ch);
    if (!one)
        ry -= (line + 1 + own) * (ch + p);

    H = ry;                         /* the field and the chat above the row */
    {                               /* it grows with its rows (wrapped), up to the chat's top */
        int rows = sx_textbox_rows_for(A.input, rw), want = ih;
        if (rows > 3)
            want = ih + (rows - 3) * sx_textbox_row_height(A.input);
        if (A.input_h > want)       /* dragged taller: that wins */
            want = A.input_h;
        else if (A.input_h && rows <= 3)
            want = A.input_h;       /* dragged smaller than 3 rows */
        int most = H - p - (top + sx_pt(A.app, 60));
        ih = want < most ? want : most > sx_pt(A.app, 30) ? most : sx_pt(A.app, 30);
    }
    int iy = H - p - ih, gp = sx_pt(A.app, 6);
    sx_widget_place(A.input, x, iy, rw, ih);
    if (A.attach_lbl->visible) {    /* the picture going along: above the field, the chat gives way */
        int aw, ah;
        sx_widget_size(A.attach_lbl, &aw, &ah);
        if (aw > rw)
            aw = rw;
        iy -= ah + p;
        sx_widget_place(A.attach_lbl, x, iy + p / 2, aw, ah);
    }
    sx_widget_place(A.grip, x, iy - gp, rw, gp);     /* its top edge: drag it */
    for (int i = 0; i < A.np; i++)
        sx_widget_place(A.chats[i], x, top, rw, iy - p - top);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &A.app->theme;
    int H = w->h - (A.log ? log_height(A.log) : 0), gh = top_bar_h();
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    if (A.bar)
        sx_fill(c, &t->sidebar, 0, gh, column_w(), H - gh);
    /* a thin line under the menu bar (as slynxedit's), and one under the persona's rows */
    int line = sx_pt(A.app, 0.75), left = A.bar ? column_w() : 0;
    sx_fill(c, &t->border, 0, gh, w->w, line);
    if (A.np && A.chosen && A.head_y)
        sx_fill(c, &t->border, left, A.head_y, w->w - left, line);
}

/* ---- aicovesx --open persona/chat (a job's notice clicked): one AIcoveSX opens it ----
 * The one that runs listens on $XDG_RUNTIME_DIR/aicovesx.sock; a second one only hands the line
 * over and is gone. slynxvoice tells it there of a persona's voice renamed, added or gone
 * ("voice\t<persona folder>\t<was>\t<now>", voices.c), slynxart the same of a look ("look\t…",
 * ../art/look.c): its persona window and list follow. */

/* a chat's name after "persona/": "<when>/chat.json", nothing that climbs out */
static int chat_name_ok(const char *name)
{
    const char *slash = strchr(name, '/');
    return *name && !strstr(name, "..") && name[0] != '.' && slash && !strcmp(slash, "/chat.json");
}

static void open_line(const char *line)     /* "persona/<when>/chat.json" */
{
    char pj[400];
    snprintf(pj, sizeof pj, "%s", line);
    sx_trim(pj);
    char *slash = strchr(pj, '/');
    if (!slash || !chat_name_ok(slash + 1))
        return;
    *slash = 0;
    chat_chosen(pj, slash + 1);
    sx_window_present(A.win);
}

static void asked(char *line)
{
    int look = !strncmp(line, "look\t", 5);    /* slynxart: "look\t<persona folder>\t<was>\t<now>" */
    if (look || !strncmp(line, "voice\t", 6)) {    /* slynxvoice: "voice\t…", the same */
        char *pdir = line + (look ? 5 : 6), *was = strchr(pdir, '\t'), *now = was ? strchr(was + 1, '\t') : NULL;
        if (!now)
            return;
        *was++ = 0;
        *now++ = 0;
        now[strcspn(now, "\r\n")] = 0;
        char home[1024];                /* only a persona's (its folder under personas) */
        personas_dir(home, sizeof home);
        size_t hl = strlen(home);
        if (!strncmp(pdir, home, hl) && pdir[hl] == '/' && !strstr(pdir, ".."))
            look ? looks_changed(pdir, was, now) : voices_tell(pdir, was, now);
        return;
    }
    open_line(line);
}

/* ---- for the Writing window (app.h) ---- */

const char *app_running(void)
{
    return A.running;
}

int app_starting(void)
{
    return A.starting >= 0 || A.start_next >= 0;
}

int app_n_ctx(void)
{
    return A.n_ctx;
}

char *app_persona_text(const Persona *p)
{
    char *t = memories_for(p, "");
    if (t)
        sx_trim(t);
    return t;
}

void app_controls(SxJson *req, const Persona *p, int style, int think)
{
    persona_settings_to(p, A.running, req);
    never_to(req, A.running);
    app_style(req, style);
    SxJson *kw = sx_json_new_object();
    sx_json_set(kw, "enable_thinking", sx_json_new_bool(think != 0));
    sx_json_set(req, "chat_template_kwargs", kw);
}

int app_start_for(const Persona *p, char *why, size_t n)
{
    if (app_starting()) {
        snprintf(why, n, "%s", _("A model is starting already."));
        return -1;
    }
    int pick = -1;
    if (p && *p->models) {           /* its own: the first of its models slynxsys has */
        char list[512];
        snprintf(list, sizeof list, "%s", p->models);
        for (char *save = NULL, *one = strtok_r(list, ",", &save); one && pick < 0; one = strtok_r(NULL, ",", &save)) {
            sx_trim(one);
            for (int i = 0; i < A.nl && pick < 0; i++)
                if (!strcasecmp(A.l[i].id, one))
                    pick = i;
        }
    }
    if (pick < 0 && n_entries())
        pick = sx_dropdown_get(A.mdrop);
    if (pick < 0 || pick >= n_entries()) {
        snprintf(why, n, "%s", _("No model to start (slynxsys → AI → Chat)."));
        return -1;
    }
    start_now(pick);
    if (app_starting())
        return 0;
    snprintf(why, n, "%s", _("the model couldn't be started (the chat window says why)"));
    return -1;
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "aicovesx"))
        return 0;
    sx_language_init();
    if (argc > 2 && !strcmp(argv[1], "--job")) {     /* no window: cron runs this */
        char pj[300];
        snprintf(pj, sizeof pj, "%s", argv[2]);
        char *slash = strchr(pj, '/');
        if (!slash) {
            fprintf(stderr, "aicovesx: --job persona/job\n");
            return 2;
        }
        *slash = 0;
        return job_run(pj, slash + 1);
    }
    const char *open_this = NULL;
    if (argc > 2 && !strcmp(argv[1], "--open")) {   /* a chat: to the AIcoveSX that runs, else here */
        if (sx_one_ask("aicovesx", argv[2]))
            return 0;
        open_this = argv[2];
    }
    if (argc > 1 && !strcmp(argv[1], "--cron-sync")) {
        char msg[200];
        int err = jobs_cron_sync(msg, sizeof msg);
        printf("%s\n", msg);
        return err ? 1 : 0;
    }
    A.app = sx_open();
    if (!A.app)
        return 1;
    aitools_on_say(picture_says);
    voice_on_made(voice_made);
    move_in();                      /* once: a persona's voice and LoRA into its own folder */
    A.pic_of = A.web_for = -1;          /* no picture, no search under way */
    A.np = personas_load(&A.p);
    persona_settings_ensure();
    A.names = calloc((size_t) (A.np ? A.np : 1), sizeof *A.names);
    A.chats = calloc((size_t) (A.np ? A.np : 1), sizeof *A.chats);
    for (int i = 0; i < A.np; i++)
        A.names[i] = A.p[i].name;
    A.win = sx_window_new(A.app, "AIcoveSX", 932, 1147, 420, 285, paint, layout, NULL);
    sx_window_main(A.win);
    A.win->on_key = on_key;
    A.files = calloc((size_t) (A.np ? A.np : 1), sizeof *A.files);
    A.tools = calloc((size_t) (A.np ? A.np : 1), sizeof *A.tools);
    A.list = plist_new(A.win);
    list_fill(-1);                  /* nobody chosen yet */
    sx_widget_on_change(A.list, list_changed, NULL);
    plist_on_action(A.list, row_action, NULL);
    plist_on_menu(A.list, list_menu, NULL);
    plist_on_move(A.list, list_moved, NULL);
    A.add = sx_button_new(A.win, _("+ New"), SX_BUTTON_NORMAL);
    sx_widget_on_change(A.add, add_clicked, NULL);
    share_on_tell(share_tell);
    A.imp = sx_button_new(A.win, _("Import…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(A.imp, import_clicked, NULL);
    A.exp = sx_button_new(A.win, _("Export…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(A.exp, export_clicked, NULL);
    A.title = sx_label_new(A.win, A.np ? _("Choose a persona") : _("No personas"), SX_LABEL_HEADING);
    A.chat_title = sx_entry_new(A.win, "", _("Untitled chat (a title: type, Enter)"));
    sx_widget_on_change(A.chat_title, title_entered, NULL);
    sx_widget_show(A.chat_title, 0);
    A.menu = menu_item(A.win, "avatar-default", _("Personas"), _("Your personas: show or hide the list"));
    sx_widget_on_change(A.menu, menu_clicked, NULL);
    A.edit = menu_item(A.win, "document-edit", _("Edit"), _("Edit this persona"));
    sx_widget_on_change(A.edit, edit_clicked, NULL);
    A.settings = menu_item(A.win, "configure", _("Settings"), _("AI settings (slynxsys)"));
    A.agent = menu_item(A.win, "system-run", _("All jobs"), _("Every persona's jobs"));
    A.writing = menu_item(A.win, "accessories-text-editor", _("Writing"), _("Longer texts: articles, blogs, stories"));
    sx_widget_on_change(A.writing, writing_clicked, NULL);
    voices_on_change(voices_changed);
    A.access = icon_new(A.win, "folder", _("File access…"));
    sx_widget_on_change(A.access, access_clicked, NULL);
    A.never = icon_new(A.win, "action-unavailable", _("Never write"));
    sx_widget_on_change(A.never, never_clicked, NULL);
    sx_widget_on_change(A.agent, agent_clicked, NULL);
    A.clock = menu_item(A.win, "appointment-soon", _("Jobs"), _("This persona's jobs"));
    sx_widget_on_change(A.clock, clock_clicked, NULL);
    sx_widget_on_change(A.settings, settings_clicked, NULL);
    A.stopall = menu_item(A.win, "media-playback-stop", _("Stop all"),
                          _("The model and every helper marked for it (pictures, voice …)"));
    sx_widget_on_change(A.stopall, stopall_clicked, NULL);
    A.data = icon_new(A.win, "folder-open", _("Data"));
    sx_widget_on_change(A.data, data_clicked, NULL);
    sx_widget_show(A.data, 0);
    A.hist = menu_item(A.win, "text-x-log", _("Chats"), _("This persona's saved chats"));
    A.know = menu_item(A.win, "folder-documents", _("Knowledge"), _("Knowledge"));
    sx_widget_on_change(A.know, know_clicked, NULL);
    sx_widget_on_change(A.hist, hist_clicked, NULL);
    A.portrait = face_new(A.win, PORTRAIT);
    A.log = log_new(A.win, 3);
    A.log_grip = grip_new(A.win, 1);
    {
        char path[1100];
        const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
        if (c && *c == '/')
            snprintf(path, sizeof path, "%s/slynx/llama-server.log", c);
        else
            snprintf(path, sizeof path, "%s/.cache/slynx/llama-server.log", home ? home : "");
        log_follow(A.log, path);
    }
    tell(_("AIcoveSX started"));
    sx_widget_on_change(A.portrait, portrait_clicked, NULL);
    A.bar = 1;                      /* open at the start: choose who you talk to */
    A.model = sx_label_new(A.win, "", SX_LABEL_SMALL);
    A.starting = A.start_next = -1;
    A.answer_model = -1;
    static const char *const NONE[] = { "" };
    A.mdrop = sx_dropdown_new(A.win, NONE, 0, -1);
    sx_dropdown_cap(A.mdrop, 240);  /* one long name mustn't take the row */
    sx_widget_on_change(A.mdrop, mdrop_changed, NULL);
    A.mbutton = sx_button_new(A.win, _("Start"), SX_BUTTON_NORMAL);
    sx_widget_on_change(A.mbutton, mbutton_clicked, NULL);
    load_models();
    A.fresh = menu_item(A.win, "list-add", _("New chat"), _("New chat"));
    sx_widget_on_change(A.fresh, fresh_clicked, NULL);
    A.del = menu_item(A.win, "edit-delete", _("Delete"), _("Delete this chat"));
    sx_widget_on_change(A.del, del_clicked, NULL);
    history_on_deleted(history_deleted);
    for (int i = 0; i < A.np; i++) {
        char empty[300];
        snprintf(empty, sizeof empty, _("Say hello to %s."), A.p[i].name);
        A.chats[i] = chat_new(A.win, empty);
        chat_set_dir(A.chats[i], A.p[i].dir);
        chat_listen(A.chats[i], *A.p[i].voice != 0);
        chat_hide_tags(A.chats[i], A.p[i].sound_tags);
        chat_on_picture(A.chats[i], picture_icon, NULL);
        chat_on_action(A.chats[i], msg_action, NULL);
        sx_widget_on_change(A.chats[i], chat_marked, NULL);
        chat_on_remember(A.chats[i], remember, NULL);
        sx_widget_show(A.chats[i], 0);     /* shown once its persona is chosen */
    }
    A.grip = grip_new(A.win, 0);
    A.input = sx_textbox_new(A.win, "", 3);
    sx_textbox_wrap(A.input, 1);    /* long messages go on in the next row */
    sx_widget_on_change(A.input, input_changed, NULL);
    A.send = sx_button_new(A.win, _("Send"), SX_BUTTON_ACCENT);
    const char *tnames[5] = { _("Web/links"), _("Pictures"), _("Voice"), _("Thinking"), "slynxnews" };
    for (int k = 0; k < 5; k++) {
        A.tool_btn[k] = pill_new(A.win, tnames[k]);
        sx_widget_on_change(A.tool_btn[k], tool_clicked, (void *) (intptr_t) k);
    }
    for (int k = 0; k < 2; k++) {
        const char *here[1] = { _("here") };
        A.from_drop[k] = sx_dropdown_new(A.win, here, 1, 0);
        sx_widget_on_change(A.from_drop[k], from_changed, (void *) (intptr_t) k);
        sx_widget_show(A.from_drop[k], 0);
    }
    const char *lens[4] = { _("None"), _("Short"), _("Medium"), _("Long") };
    const char *styles[4] = { _("None"), _("Factual"), _("Creative"), _("Story") };
    A.len_drop = sx_dropdown_new(A.win, lens, 4, 0);
    sx_dropdown_label(A.len_drop, _("Length"));
    sx_widget_on_change(A.len_drop, length_changed, NULL);
    A.style_drop = sx_dropdown_new(A.win, styles, 4, 0);
    sx_dropdown_label(A.style_drop, _("Style"));
    sx_widget_on_change(A.style_drop, style_changed, NULL);
    A.mode_drop = sx_dropdown_new(A.win, (const char *[]) { _("None") }, 1, 0);
    sx_dropdown_label(A.mode_drop, _("Mode"));
    sx_widget_on_change(A.mode_drop, mode_changed, NULL);
    sx_widget_show(A.mode_drop, 0);
    editor_on_mode(mode_renamed);
    sx_widget_on_change(A.send, send_clicked, NULL);
    A.clip = icon_button(A.win, "image-x-generic", _("A picture with your message (a model with eyes sees it). "
                                                     "Pasting or dropping one works too."));
    sx_widget_on_change(A.clip, clip_clicked, NULL);
    A.mic = icon_button(A.win, "music-microphone", _("Hold to talk; let go and your words land in the field "
                                                       "(slynxsys → AI → Listen)"));
    A.mic->cls = &MIC;
    A.attach_lbl = sx_button_new(A.win, "", SX_BUTTON_NORMAL);
    sx_widget_on_change(A.attach_lbl, attach_removed, NULL);
    sx_widget_show(A.attach_lbl, 0);
    sx_window_take_drops(A.win, dropped, NULL);
    A.meter = meter_new(A.win);
    A.summarise = sx_button_new(A.win, _("Summarise"), SX_BUTTON_NORMAL);
    sx_widget_on_change(A.summarise, summarise_clicked, NULL);
    sx_widget_show(A.summarise, 0);
    if (!A.np) {
        char dir[1024], t[1300];
        personas_dir(dir, sizeof dir);
        snprintf(t, sizeof t, _("No personas in %s"), dir);
        sx_label_set(A.model, t);
        sx_widget_disable(A.send, 1);
    } else {                        /* the top one of the bar, a new chat: talk, or choose another */
        plist_set(A.list, 0);
        pick(0);
    }
    show_chosen();
    update_button();
    sx_window_relayout(A.win);
    sx_window_focus(A.win, A.input);
    check_model();
    sx_one_listen(A.app, "aicovesx", asked);
    if (open_this)
        open_line(open_this);
    sx_main(A.app);
    if (A.stream)
        stream_stop(A.stream);
    personas_free(A.p, A.np);
    free(A.names);
    free(A.chats);
    free(A.files);
    free(A.tools);
    return 0;
}
