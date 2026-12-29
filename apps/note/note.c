/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnote: notifications as bubbles, drawn from the theme.
 *
 * Programs send notifications the freedesktop.org way: org.freedesktop.Notifications on the
 * session D-Bus (Firefox, Thunderbird, Signal, Steam, notify-send …). slynxnote owns that name and
 * shows each as a bubble in the top right corner, newest on top: the program's name, the summary,
 * the text, its buttons (actions). A bubble goes after a few seconds (or the time the program
 * asks); a critical one (urgency 2: battery, errors) stays until clicked. A click on a bubble is
 * its "default" action if it has one, and closes it. Its × (top right), a right or a middle click
 * close it and open nothing: five of a program's bubbles go without five of its windows.
 *
 * Every notification is also kept in ~/.cache/slynx/notifications (the last 50), where
 * slynxcontrol shows the recent ones.
 *
 * D-Bus through libdbus, the freedesktop.org library in plain C (not GNOME's GDBus): its one
 * connection's socket is watched by sx_main next to X's. The same process keeps the tray's list
 * (tray.c): slynx's D-Bus service. */
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define NAME "org.freedesktop.Notifications"
#define PATH "/org/freedesktop/Notifications"
#define MAX_BUBBLES 6
#define MAX_ACTIONS 4
#define DEFAULT_MS 6000

enum { CLOSED_EXPIRED = 1, CLOSED_DISMISSED = 2, CLOSED_ASKED = 3 };

typedef struct {
    unsigned id;
    SxWindow *win;
    char app[96], summary[256], body[1024];
    char action_key[MAX_ACTIONS][64], action_label[MAX_ACTIONS][64];
    int n_actions, has_default, critical, timer;
    long long until;                /* when it goes (now_ms) */
    SxWidget *l_app, *l_summary, *l_body, *b_x, *buttons[MAX_ACTIONS];
} Bubble;

static SxApp *A;
static DBusConnection *BUS;
static Bubble *B[MAX_BUBBLES];
static int NB;
static unsigned NEXT_ID = 1;

/* ---- the signals back to the program ---- */
static void signal_closed(unsigned id, unsigned reason)
{
    DBusMessage *m = dbus_message_new_signal(PATH, NAME, "NotificationClosed");
    dbus_message_append_args(m, DBUS_TYPE_UINT32, &id, DBUS_TYPE_UINT32, &reason, DBUS_TYPE_INVALID);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

static void signal_action(unsigned id, const char *key)
{
    DBusMessage *m = dbus_message_new_signal(PATH, NAME, "ActionInvoked");
    dbus_message_append_args(m, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING, &key, DBUS_TYPE_INVALID);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

/* ---- the bubbles: top right, newest on top ---- */
static int bubble_w(void)
{
    return sx_pt(A, 285);
}

static int bubble_h(Bubble *b)
{
    int pad = sx_space(A, SX_TO_LABEL), gap = sx_pt(A, 3);
    int h = 2 * pad + sx_font_height(A->font_small) + gap + sx_font_height(A->font);
    if (b->body[0])
        h += gap + sx_para_height(b->l_body, bubble_w() - 2 * pad);
    if (b->n_actions)
        h += sx_space(A, SX_ROW) + sx_control_height(A);
    return h;
}

static void place_all(void)
{
    int mx, my, mw, mh;                             /* top right of the main monitor, where the bar is */
    sx_main_monitor(A, &mx, &my, &mw, &mh);
    int m = sx_pt(A, 12), y = my + m;
    for (int i = NB - 1; i >= 0; i--) {             /* the newest is last in the list: on top */
        int h = bubble_h(B[i]);
        sx_window_move(B[i]->win, mx + mw - bubble_w() - m, y, bubble_w(), h);
        y += h + sx_pt(A, 6);
    }
}

static void forget(Bubble *b, unsigned reason)
{
    for (int i = 0; i < NB; i++)
        if (B[i] == b) {
            memmove(&B[i], &B[i + 1], (size_t) (NB - i - 1) * sizeof B[0]);
            NB--;
            break;
        }
    if (b->timer)
        sx_after_cancel(A, b->timer);
    b->win->on_destroy = NULL;
    sx_window_close(b->win);
    signal_closed(b->id, reason);
    free(b);
    place_all();
}

static long long now_ms(void)          /* goes on while the computer sleeps, a timer doesn't */
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void expired(SxApp *app, void *data)
{
    Bubble *b = data;
    long long left = b->until - now_ms();
    b->timer = 0;
    if (left > 0) {                     /* a long one: looked at once a minute */
        b->timer = sx_after(app, left < 60000 ? (int) left : 60000, expired, b);
        return;
    }
    forget(b, CLOSED_EXPIRED);
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    Bubble *b = data;
    SxTheme *t = &w->app->theme;
    int bw = sx_pt(w->app, 1.5) > 1 ? sx_pt(w->app, 1.5) : 2;
    sx_fill(c, b->critical ? &t->danger : &t->border, 0, 0, w->w, w->h);
    sx_fill(c, &t->surface, b->critical ? bw : 1, b->critical ? bw : 1, w->w - 2 * (b->critical ? bw : 1),
            w->h - 2 * (b->critical ? bw : 1));
    sx_fill(c, &t->accent, 0, 0, sx_pt(w->app, 2.25), w->h);    /* the theme's mark on the left */
}

static void layout(SxWindow *w, void *data)
{
    Bubble *b = data;
    SxApp *a = w->app;
    int pad = sx_space(a, SX_TO_LABEL), gap = sx_pt(a, 3), x = pad + sx_pt(a, 2.25), width = w->w - x - pad;
    int y = pad, ch = sx_control_height(a), top = width - ch - gap;   /* the × at the top right */
    sx_widget_place(b->b_x, w->w - pad - ch, pad / 2, ch, ch);
    sx_widget_place(b->l_app, x, y, top, sx_font_height(a->font_small));
    y += sx_font_height(a->font_small) + gap;
    sx_widget_place(b->l_summary, x, y, top, sx_font_height(a->font));
    y += sx_font_height(a->font);
    if (b->body[0]) {
        int h = sx_para_height(b->l_body, width);
        sx_widget_place(b->l_body, x, y + gap, width, h);
        y += gap + h;
    }
    int bx = x;
    for (int i = 0; i < b->n_actions; i++) {
        int bw2, bh;
        sx_widget_size(b->buttons[i], &bw2, &bh);
        sx_widget_place(b->buttons[i], bx, y + sx_space(a, SX_ROW), bw2, sx_control_height(a));
        bx += bw2 + sx_space(a, SX_ROW);
    }
}

static void on_button(SxWidget *w, void *data)
{
    Bubble *b = data;
    for (int i = 0; i < b->n_actions; i++)
        if (b->buttons[i] == w) {
            signal_action(b->id, b->action_key[i]);
            break;
        }
    forget(b, CLOSED_DISMISSED);
}

/* its ×: closed, nothing opened */
static void on_x(SxWidget *w, void *data)
{
    (void) w;
    forget(data, CLOSED_DISMISSED);
}

/* a click anywhere else on the bubble: its default action, if any; closed either way. A right or a
 * middle click only closes it */
static void on_xevent(SxWindow *w, XEvent *ev, void *data)
{
    (void) w;
    (void) ev;
    (void) data;
}

typedef struct {
    SxWidget base;
    Bubble *b;
} Catcher;

static void catch_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    Bubble *b = ((Catcher *) w)->b;
    if (button == Button1 && b->has_default)
        signal_action(b->id, "default");
    forget(b, CLOSED_DISMISSED);
}

static const SxClass CATCHER = { .name = "bubble click", .press = catch_press };

/* "<b>bold</b> &amp; more": the text only (markup isn't drawn yet) */
static void plain(char *s)
{
    char *o = s;
    for (char *p = s; *p;) {
        if (*p == '<') {
            char *e = strchr(p, '>');
            if (e) {
                p = e + 1;
                continue;
            }
        }
        if (*p == '&') {
            static const struct { const char *e; char c; } ENT[] = { { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' },
                                                                     { "&quot;", '"' }, { "&apos;", '\'' } };
            int done = 0;
            for (size_t k = 0; k < sizeof ENT / sizeof ENT[0] && !done; k++)
                if (!strncmp(p, ENT[k].e, strlen(ENT[k].e))) {
                    *o++ = ENT[k].c;
                    p += strlen(ENT[k].e);
                    done = 1;
                }
            if (done)
                continue;
        }
        *o++ = *p++;
    }
    *o = 0;
}

/* ---- the history for slynxcontrol: the last 50, one per line, newest last ---- */
static void keep(const Bubble *b)
{
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char dir[1024], path[1100];
    if (xdg && *xdg)
        snprintf(dir, sizeof dir, "%s/slynx", xdg);
    else
        snprintf(dir, sizeof dir, "%s/.cache/slynx", home ? home : ".");
    char parent[1024];
    snprintf(parent, sizeof parent, "%s", dir);
    *strrchr(parent, '/') = 0;
    mkdir(parent, 0755);
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/notifications", dir);
    char lines[50][1600];
    int n = 0;
    FILE *f = fopen(path, "r");
    while (f && fgets(lines[n % 50], sizeof lines[0], f))
        n++;
    if (f)
        fclose(f);
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    unlink(tmp);                        /* only its owner reads it: mail subjects, lines of a chat */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        return;
    }
    int from = n > 49 ? n - 49 : 0;
    for (int i = from; i < n; i++)
        fputs(lines[i % 50], f);
    /* time, program, summary, text: tabs and newlines become spaces */
    char fields[3][1024];
    snprintf(fields[0], sizeof fields[0], "%s", b->app);
    snprintf(fields[1], sizeof fields[1], "%s", b->summary);
    snprintf(fields[2], sizeof fields[2], "%s", b->body);
    for (int k = 0; k < 3; k++)
        for (char *p = fields[k]; *p; p++)
            if (*p == '\t' || *p == '\n' || *p == '\r')
                *p = ' ';
    fprintf(f, "%ld\t%s\t%s\t%s\n", (long) time(NULL), fields[0], fields[1], fields[2]);
    if (fclose(f) == 0)
        rename(tmp, path);
}

/* ---- the methods ---- */
static Bubble *find(unsigned id)
{
    for (int i = 0; i < NB; i++)
        if (B[i]->id == id)
            return B[i];
    return NULL;
}

static int OWN;                         /* the keyboard's bubble: an answer to your own key, shown always */

static unsigned notify(DBusMessage *msg)
{
    DBusMessageIter it, arr;
    const char *app = "", *icon = "", *summary = "", *body = "";
    dbus_uint32_t replaces = 0;
    dbus_int32_t timeout = -1;
    int critical = 0;
    Bubble *b = calloc(1, sizeof *b);
    /* exactly the spec's arguments, or nothing: every get_basic below trusts these types
     * (security review: a wrong one gave a wild string pointer, or 8 bytes into a 4-byte uint) */
    if (!b || !dbus_message_has_signature(msg, "susssasa{sv}i") || !dbus_message_iter_init(msg, &it))
        goto bad;
    if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_STRING)
        goto bad;
    dbus_message_iter_get_basic(&it, &app);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &replaces);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &icon);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &summary);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &body);
    dbus_message_iter_next(&it);
    /* actions: key, label, key, label … */
    dbus_message_iter_recurse(&it, &arr);
    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
        const char *key, *label = "";
        dbus_message_iter_get_basic(&arr, &key);
        if (!dbus_message_iter_next(&arr))
            break;
        dbus_message_iter_get_basic(&arr, &label);
        dbus_message_iter_next(&arr);
        if (!strcmp(key, "default"))
            b->has_default = 1;
        else if (b->n_actions < MAX_ACTIONS) {
            snprintf(b->action_key[b->n_actions], sizeof b->action_key[0], "%s", key);
            snprintf(b->action_label[b->n_actions], sizeof b->action_label[0], "%s", label);
            b->n_actions++;
        }
    }
    dbus_message_iter_next(&it);
    /* hints: we look at "urgency" (a byte: 0 low, 1 normal, 2 critical) */
    DBusMessageIter dict;
    dbus_message_iter_recurse(&it, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, var;
        const char *hint;
        dbus_message_iter_recurse(&dict, &entry);
        dbus_message_iter_get_basic(&entry, &hint);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &var);
        if (!strcmp(hint, "urgency") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_BYTE) {
            unsigned char u;
            dbus_message_iter_get_basic(&var, &u);
            critical = u == 2;
        }
        dbus_message_iter_next(&dict);
    }
    dbus_message_iter_next(&it);
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_INT32)
        dbus_message_iter_get_basic(&it, &timeout);

    Bubble *old = replaces ? find(replaces) : NULL;
    if (old) {                      /* the same notification, news: the old bubble goes quietly */
        b->id = old->id;
        for (int i = 0; i < NB; i++)
            if (B[i] == old) {
                memmove(&B[i], &B[i + 1], (size_t) (NB - i - 1) * sizeof B[0]);
                NB--;
            }
        if (old->timer)
            sx_after_cancel(A, old->timer);
        sx_window_close(old->win);
        free(old);
    } else {
        b->id = NEXT_ID++;
    }
    snprintf(b->app, sizeof b->app, "%s", *app ? app : "a program");
    snprintf(b->summary, sizeof b->summary, "%s", summary);
    snprintf(b->body, sizeof b->body, "%s", body);
    plain(b->summary);
    plain(b->body);
    b->critical = critical;
    keep(b);
    if (!critical && !OWN) {            /* do not disturb (lib/quiet.c): in the history only */
        int quiet = sx_quiet() != 0;
        if (quiet || (sx_setting_bool("note", "quiet-fullscreen", 0) && sx_front_fullscreen(A))) {
            unsigned id = b->id;
            if (quiet)
                sx_quiet_miss(A);
            free(b);
            place_all();
            return id;
        }
    }

    if (NB == MAX_BUBBLES)          /* too many at once: the oldest goes */
        forget(B[0], CLOSED_EXPIRED);
    b->win = sx_bubble_new(A, 0, 0, bubble_w(), sx_pt(A, 75), paint, NULL, b);
    b->l_app = sx_label_new(b->win, b->app, SX_LABEL_SMALL);
    b->l_summary = sx_label_new(b->win, b->summary, SX_LABEL_NORMAL);
    b->l_body = sx_para_new(b->win, b->body, SX_LABEL_DIM);
    /* a click goes to the topmost widget under it: the catcher over the text, the buttons over it */
    Catcher *c = calloc(1, sizeof *c);
    c->base.cls = &CATCHER;
    c->base.visible = 1;
    c->b = b;
    sx_window_add(b->win, &c->base);
    b->b_x = sx_button_new(b->win, "×", SX_BUTTON_NORMAL);
    sx_widget_on_change(b->b_x, on_x, b);
    sx_widget_tip(b->b_x, _("Close it, open nothing (a right click too)"));
    for (int i = 0; i < b->n_actions; i++) {
        b->buttons[i] = sx_button_new(b->win, b->action_label[i], i ? SX_BUTTON_NORMAL : SX_BUTTON_ACCENT);
        sx_widget_on_change(b->buttons[i], on_button, b);
    }
    b->win->layout = layout;
    b->win->on_xevent = on_xevent;
    sx_widget_place(&c->base, 0, 0, 10000, 10000);   /* everything a button doesn't take */
    B[NB++] = b;
    place_all();
    sx_window_relayout(b->win);
    int ms = timeout > 0 ? timeout : DEFAULT_MS;
    if (!critical && timeout != 0) {
        b->until = now_ms() + ms;
        b->timer = sx_after(A, ms < 60000 ? ms : 60000, expired, b);
    }
    return b->id;
bad:
    free(b);
    return 0;
}

/* a bubble of our own (the keyboard's: keys.c), through the same way as any program's */
unsigned note_notify(DBusMessage *msg)
{
    OWN = 1;
    unsigned id = notify(msg);
    OWN = 0;
    return id;
}

/* X events for windows that aren't ours: the keyboard's switch, else the old-style tray */
static void other(SxApp *a, XEvent *ev, void *data)
{
    int keys_event(SxApp *a, XEvent *ev);
    void xembed_event(SxApp *a, XEvent *ev, void *data);
    if (!keys_event(a, ev))
        xembed_event(a, ev, data);
}

static DBusHandlerResult handle(DBusConnection *c, DBusMessage *msg, void *data)
{
    (void) data;
    if (dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL ||
        strcmp(dbus_message_get_interface(msg) ? dbus_message_get_interface(msg) : NAME, NAME))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *m = dbus_message_get_member(msg);
    DBusMessage *reply = NULL;
    if (!strcmp(m, "Notify")) {
        dbus_uint32_t id = notify(msg);
        reply = dbus_message_new_method_return(msg);
        dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    } else if (!strcmp(m, "CloseNotification")) {
        dbus_uint32_t id = 0;
        dbus_message_get_args(msg, NULL, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
        Bubble *b = find(id);
        if (b)
            forget(b, CLOSED_ASKED);
        reply = dbus_message_new_method_return(msg);
    } else if (!strcmp(m, "GetCapabilities")) {
        static const char *caps[] = { "body", "actions", "persistence" };
        const char **p = caps;
        reply = dbus_message_new_method_return(msg);
        dbus_message_append_args(reply, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &p, 3, DBUS_TYPE_INVALID);
    } else if (!strcmp(m, "GetServerInformation")) {
        const char *name = "slynxnote", *vendor = "slynx", *version = "0.1", *spec = "1.2";
        reply = dbus_message_new_method_return(msg);
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &vendor, DBUS_TYPE_STRING,
                                 &version, DBUS_TYPE_STRING, &spec, DBUS_TYPE_INVALID);
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    dbus_connection_flush(c);
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* D-Bus has something for us: read it and handle everything that came */
static void on_theme(SxApp *app, void *data)
{
    (void) app; (void) data;
    place_all();
}

/* the bus went away: so does the session */
static void bus_lost(SxApp *app)
{
    app->quit = 1;
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxnote"))
        return 0;
    A = sx_open();
    if (!A)
        return 1;
    A->stay = 1;                    /* a service: no bubble open is fine */
    A->on_theme = on_theme;
    DBusError err;
    dbus_error_init(&err);
    BUS = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!BUS) {
        fprintf(stderr, "slynxnote: no session bus: %s\n", err.message);
        return 1;
    }
    int r = dbus_bus_request_name(BUS, NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE, &err);
    if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        fprintf(stderr, "slynxnote: another notification service runs already\n");
        return 1;
    }
    static const DBusObjectPathVTable vt = { .message_function = handle };
    dbus_connection_register_object_path(BUS, PATH, &vt, NULL);
    int tray_start(DBusConnection *bus);
    tray_start(BUS);                    /* the tray's watcher, on the same bus (tray.c) */
    int xembed_start(SxApp *a, DBusConnection *bus);
    xembed_start(A, BUS);               /* old-style tray icons (Wine …) into it (xembed.c) */
    void keys_start(SxApp *a);
    keys_start(A);                      /* a bubble when the keyboard layout switches (keys.c) */
    A->on_other = other;
    sx_dbus_watch(A, BUS, bus_lost);
    sx_main(A);
    return 0;
}
