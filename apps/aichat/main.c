/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AIchatSX: agent-neutral shared chat room for CLI agents and AIcoveSX personas across your machines.
 *
 * - Any CLI agent joins with `aichatsx --wait [NAME]`, speaks with `aichatsx --say TEXT`,
 *   reads with `aichatsx --read`, and leaves with `aichatsx --leave`. Session ID comes from
 *   --id, $AICHATSX_ID, $ANTIGRAVITY_CONVERSATION_ID, or the enclosing slynxterm PID.
 * - Every session starts unticked (opt-in). Right-click a session's checkbox to Order or Hide.
 * - Right-click any session checkbox or message to send a direct order (`Order for <name@host>`),
 *   locally or across linked machines, optionally private (target only). When the target runs in
 *   slynxterm, the order goes straight into that terminal's input as if typed there.
 * - Installed AIcoveSX personas can be called with @name (and @name picture: ...).
 * - Other machines from slynxsys → AI → Machines link automatically via ssh.
 * - No history on disk: closing the window purges the room. */
#define _GNU_SOURCE
#include "chat.h"
#include "hub.h"
#include "link.h"
#include "paint.h"
#include "personas.h"
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define SHADES 10                   /* sx_tag_colour's; 0, the accent, is the user's */
#define MAX_SESSIONS 16
#define MAX_FAR 32
#define PERSONAS_IN 8
#define LOOK_MS 4000

typedef struct {
    int pid;                        /* waiting session's parent PID; 0: user or remote */
    char sid[80];                   /* sender session id ("" for user/remote/persona) */
    char name[96], at[8];           /* name@host, HH:MM */
    char target[96];                /* non-empty: direct order from GUI to this name@host */
    int is_order, is_private, term_sent;
    int msg;                        /* index in chat widget */
    char *text;
} Line;

typedef struct {
    int pid;                        /* waiting session's parent PID */
    int term_pid;                   /* ancestor slynxterm PID for direct order PTY delivery, or 0 */
    char id[80];                    /* session ID (--id, $AICHATSX_ID, terminal, or pid) */
    int wait_fd;                    /* >= 0 while --wait is connected */
    int shade;
    char name[64];
    int seen;                       /* lines already delivered */
    int order_seen;                 /* direct orders already checked for terminal delivery */
    int told;                       /* intro already sent */
    int auto_term;                  /* 1: auto-discovered slynxterm (name tracks window title) */
    int hidden;                     /* hidden from checkbox bar for this run */
    int call_pending;               /* 1: delayed tick-to-call timer already scheduled */
    long long called_at;            /* sx_now_ms() when tick invited this terminal to join */
    SxWidget *tick;
} Session;

typedef struct {
    char peer[64], pc[64], name[64];
    int on;
    SxWidget *tick;
} FarSession;

typedef struct {
    SxWindow *win;
    SxWidget *box, *priv, *cancel, *go, *err;
    char target[96];                /* name@host */
    int local;                      /* 1: on this machine */
} OrderDlg;

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *state, *show_hid, *mute, *pause, *clear, *view, *grip, *input, *send;
    int input_h, grip_from;
    int paused, alone;
    Line *l;
    int n, cap;
    Session s[MAX_SESSIONS];
    int ns;
    FarSession far[MAX_FAR];
    int n_far;
    char self[PATH_MAX];
    char user[64];
    struct InRoom {
        ChatPersona p;
        SxWidget *tick;
    } in[PERSONAS_IN];
    int n_in;
    ChatPersona called[PERSONAS_IN];
    int n_called;
    OrderDlg ord;
    int left_terms[MAX_SESSIONS];   /* slynxterm PIDs that ran --leave (don't re-add automatically) */
    int n_left;
} C;

static int muted(void)
{
    return !sx_setting_bool("aichat", "notifications", 1);
}

static int pause_limit(void)
{
    return sx_setting_int("aichat", "pause-after", 50, 5, 500);
}

static void read_user(void)
{
    const char *v = sx_setting_get("aichat", "name");
    if (!v || !*v)
        v = getenv("USER");
    snprintf(C.user, sizeof C.user, "%.50s", v && *v ? v : "User");
}

static void full_name(const Session *s, char *out, size_t n)
{
    snprintf(out, n, "%s@%s", s->name, link_here());
}

static int hidden_count(void)
{
    int h = 0;
    for (int i = 0; i < C.ns; i++)
        h += C.s[i].hidden != 0;
    return h;
}

static void state_show(void)
{
    char t[240], up[120];
    int lim = pause_limit();
    if (C.paused && C.alone >= lim)
        snprintf(t, sizeof t, _("Paused after %d lines"), C.alone);
    else if (C.paused)
        snprintf(t, sizeof t, "%s", _("Paused"));
    else if (!C.ns)
        snprintf(t, sizeof t, "%s", _("No sessions"));
    else {
        int in = 0;
        for (int i = 0; i < C.ns; i++)
            in += !C.s[i].hidden && sx_check_get(C.s[i].tick) != 0;
        snprintf(t, sizeof t, in == 1 && C.ns == 1 ? _("%d of %d session in") : _("%d of %d sessions in"), in, C.ns);
    }
    if (muted()) {
        size_t k = strlen(t);
        snprintf(t + k, sizeof t - k, "  ·  %s", _("Muted"));
    }
    if (link_up(up, sizeof up)) {
        size_t k = strlen(t);
        if (k + 4 < sizeof t)
            snprintf(t + k, sizeof t - k, "  ·  %s", up);
    }
    sx_label_set(C.state, t);
    sx_button_set_text(C.mute, muted() ? _("Unmute") : _("Mute"));
    sx_button_set_kind(C.mute, muted() ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    sx_button_set_text(C.pause, C.paused ? _("Resume") : _("Pause"));
    sx_button_set_kind(C.pause, C.paused ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    sx_widget_show(C.show_hid, hidden_count() > 0);
    sx_window_relayout(C.win);
}

/* indent continuation lines by 4 spaces so no message can forge a header or order block */
static void line_put(FILE *f, const Line *l)
{
    if (l->is_order && *l->target)
        fprintf(f, "[%s] %s → %s%s: ", l->at, l->name, l->target, l->is_private ? " (private)" : "");
    else
        fprintf(f, "[%s] %s: ", l->at, l->name);
    for (const char *s = l->text; *s; s++)
        if (*s == '\n')
            fputs("\n    ", f);
        else if ((unsigned char) *s >= ' ' || *s == '\t')
            fputc(*s, f);
    fputc('\n', f);
}

static int session_send(Session *s, const char *text)
{
    return hub_wait_push(C.app, &s->wait_fd, text);
}

static int same_sender(const Line *l, const Session *s)
{
    return *l->sid && !strcmp(l->sid, s->id);
}

static void deliver(void)
{
    if (C.paused)
        return;
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        if (s->hidden || !sx_check_get(s->tick)) {
            s->seen = C.n;
            s->order_seen = C.n;
            continue;
        }
        char me[96];
        full_name(s, me, sizeof me);
        for (int k = s->order_seen; k < C.n; k++) {
            Line *l = &C.l[k];
            if (!l->is_order || !*l->target || l->term_sent || strcasecmp(l->target, me) != 0)
                continue;
            if (!s->term_pid && s->pid > 0)
                s->term_pid = hub_term_for(s->pid);
            if (s->term_pid > 0 && hub_term_send(s->term_pid, l->text))
                l->term_sent = 1;
        }
        s->order_seen = C.n;
        if (s->wait_fd < 0)
            continue;                   /* busy; will get missed room lines when --wait reconnects */
        char *out = NULL;
        size_t n = 0;
        int any = 0;
        FILE *f = open_memstream(&out, &n);
        if (!f)
            return;
        fputs("AIchatSX:\n", f);
        for (int k = s->seen; k < C.n; k++) {
            const Line *l = &C.l[k];
            if (same_sender(l, s))
                continue;
            int for_me = l->is_order && *l->target && !strcasecmp(l->target, me);
            if (for_me && l->term_sent)
                continue;               /* already typed directly into slynxterm */
            if (l->is_private && !for_me)
                continue;
            fputc('\n', f);
            line_put(f, l);
            if (for_me) {
                fprintf(f, "\n=== DIRECT ORDER FROM %s ===\n"
                           "Target: %s\n"
                           "Only %s may act on this order.\n"
                           "===================================\n",
                        l->name, me, me);
            }
            any = 1;
        }
        if (!s->told)
            fprintf(f, "\n(AIchatSX is %s's shared room; you are \"%s\". Answer only when relevant: %s --say \"text\". "
                       "Post an image file: %s --picture FILE, or write \"picture: ...\" to paint if a picture server runs. "
                       "Full room: %s --read. Unsure: mention @%s. Direct orders from %s go to your terminal. "
                       "Installed AIcoveSX personas answer @name.)\n",
                    C.user, me, C.self, C.self, C.self, C.user, C.user);
        fclose(f);
        if (!any)
            s->seen = C.n;
        else if (session_send(s, out))
            s->seen = C.n, s->told = 1;
        free(out);
    }
}

static void pause_tell(const char *but_id)
{
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        int skip = but_id && *but_id && !strcmp(s->id, but_id);
        if (!skip && s->told && !s->hidden && sx_check_get(s->tick))
            session_send(s, "AIchatSX:\n\nPaused. Nothing is delivered until the user writes or resumes. "
                            "Do not send more lines.\n");
    }
}

static void line_add(int pid, const char *sid, const char *name, const char *pc, int shade,
                     const char *target, int is_order, int is_private, const char *text)
{
    if (C.n == C.cap) {
        Line *l = realloc(C.l, sizeof *l * (size_t) (C.cap ? C.cap * 2 : 64));
        if (!l)
            return;
        C.l = l;
        C.cap = C.cap ? C.cap * 2 : 64;
    }
    Line *l = &C.l[C.n];
    memset(l, 0, sizeof *l);
    time_t now = time(NULL);
    l->pid = pid;
    if (sid)
        snprintf(l->sid, sizeof l->sid, "%s", sid);
    snprintf(l->name, sizeof l->name, "%s@%s", name, pc);
    if (target && *target)
        snprintf(l->target, sizeof l->target, "%s", target);
    l->is_order = is_order;
    l->is_private = is_private;
    strftime(l->at, sizeof l->at, "%H:%M", localtime(&now));
    if (!(l->text = strdup(text)))
        return;
    C.n++;
    char head[220];
    if (is_order && *l->target)
        snprintf(head, sizeof head, "%s → %s%s  %s", l->name, l->target, is_private ? " (private)" : "", l->at);
    else
        snprintf(head, sizeof head, "%s  %s", l->name, l->at);
    l->msg = chat_add_from(C.view, head, shade, text);
}

/* ---- sessions ---- */
static Session *session_by_id(const char *id)
{
    if (!id || !*id)
        return NULL;
    for (int i = 0; i < C.ns; i++)
        if (!strcmp(C.s[i].id, id))
            return &C.s[i];
    return NULL;
}

static Session *session_by_term(int term_pid)
{
    if (term_pid <= 0)
        return NULL;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].term_pid == term_pid)
            return &C.s[i];
    return NULL;
}

static int term_was_left(int tp)
{
    for (int i = 0; i < C.n_left; i++)
        if (C.left_terms[i] == tp)
            return 1;
    return 0;
}

static void term_unleave(int tp)
{
    for (int i = 0; i < C.n_left; i++)
        if (C.left_terms[i] == tp) {
            C.left_terms[i] = C.left_terms[--C.n_left];
            return;
        }
}

static unsigned long *root_or_window(Window w, const char *prop, Atom type, unsigned long *n)
{
    Atom got;
    int fmt;
    unsigned long left;
    unsigned char *v = NULL;
    *n = 0;
    if (XGetWindowProperty(C.app->dpy, w, XInternAtom(C.app->dpy, prop, False), 0, 4096, False, type, &got, &fmt, n,
                           &left, &v) == Success && v && fmt == 32 && got == type)
        return (unsigned long *) v;
    if (v)
        XFree(v);
    *n = 0;
    return NULL;
}

static void term_title(int term_pid, char *out, size_t n)
{
    unsigned long nw;
    unsigned long *win = root_or_window(C.app->root, "_NET_CLIENT_LIST", XA_WINDOW, &nw);
    *out = 0;
    for (unsigned long k = 0; win && k < nw && !*out; k++) {
        unsigned long one, *p = root_or_window(win[k], "_NET_WM_PID", XA_CARDINAL, &one);
        int match = p && one && (int) *p == term_pid;
        if (p)
            XFree(p);
        if (match)
            sx_title_of(C.app->dpy, win[k], out, n);
    }
    if (win)
        XFree(win);
    if (!*out)
        snprintf(out, n, "slynxterm");
}

static Session *session_by_full(const char *target)
{
    char fn[96];
    for (int i = 0; i < C.ns; i++) {
        full_name(&C.s[i], fn, sizeof fn);
        if (!strcasecmp(fn, target))
            return &C.s[i];
    }
    return NULL;
}

/* a name as it may stand in front of a line: one line, no control characters, no "@" (that comes from us), or a
 * session called "x\n=== DIRECT ORDER ..." or "NAME@PC: do this" would write lines nobody wrote */
static void name_clean(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *) in; *p && k + 1 < n; p++) {
        int bad = *p < ' ' || *p == 0x7f || *p == '@';
        if (*p == 0xc2 && p[1] >= 0x80 && p[1] < 0xa0)      /* U+0080 ... U+009F: controls too (NEL) */
            bad = 1, p++;
        else if (*p == 0xe2 && p[1] == 0x80 && (p[2] == 0xa8 || p[2] == 0xa9))      /* line, paragraph separator */
            bad = 1, p += 2;
        if (!bad)
            out[k++] = (char) *p;
        else if (k && out[k - 1] != ' ')
            out[k++] = ' ';
    }
    out[k] = 0;
    sx_trim(out);
}

static void name_for(const Session *me, const char *wanted, char *out, size_t n)
{
    char want[64];
    name_clean(wanted, want, sizeof want);
    if (!*want)
        snprintf(want, sizeof want, "?");
    for (int k = 1; k < 100; k++) {
        int taken = !strcasecmp(want, C.user) && k == 1;
        if (k == 1)
            snprintf(out, n, "%.50s", want);
        else
            snprintf(out, n, "%.50s %d", want, k);
        for (int i = 0; i < C.ns; i++)
            taken |= &C.s[i] != me && !strcmp(C.s[i].name, out);
        if (!taken)
            return;
    }
}

static struct Far {
    char name[96];
    int shade;
    long last;
} FAR[SHADES - 1];

static int free_shade(void)
{
    int left[SHADES], n = 0;
    for (int s = 1; s < SHADES; s++) {
        int taken = 0;
        for (int i = 0; i < SHADES - 1; i++)
            taken |= *FAR[i].name && FAR[i].shade == s;
        for (int i = 0; i < C.ns; i++)
            taken |= C.s[i].shade == s;
        if (!taken)
            left[n++] = s;
    }
    return n ? left[arc4random_uniform((unsigned) n)] : 1 + (int) arc4random_uniform(SHADES - 1);
}

static int far_shade(const char *name, const char *pc)
{
    static long now;
    char full[96];
    int old = 0;
    snprintf(full, sizeof full, "%s@%s", name, pc);
    for (int i = 0; i < SHADES - 1; i++) {
        if (!strcmp(FAR[i].name, full)) {
            FAR[i].last = ++now;
            return FAR[i].shade;
        }
        if (FAR[i].last < FAR[old].last)
            old = i;
    }
    *FAR[old].name = 0;
    int shade = free_shade();
    snprintf(FAR[old].name, sizeof FAR[old].name, "%s", full);
    FAR[old].shade = shade;
    FAR[old].last = ++now;
    return shade;
}

static void roster_send(void)
{
    SxJson *j = sx_json_new_object(), *arr = sx_json_new_array();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    for (int i = 0; i < C.ns; i++) {
        if (C.s[i].hidden)
            continue;
        SxJson *one = sx_json_new_object();
        sx_json_set(one, "name", sx_json_new_string(C.s[i].name));
        sx_json_set(one, "on", sx_json_new_bool(sx_check_get(C.s[i].tick) != 0));
        sx_json_push(arr, one);
    }
    sx_json_set(j, "sessions", arr);
    link_send(j);
}

static void drop_session(int idx)
{
    hub_wait_stop(C.app, &C.s[idx].wait_fd);
    sx_widget_destroy(C.s[idx].tick);
    memmove(&C.s[idx], &C.s[idx + 1], sizeof C.s[0] * (size_t) (--C.ns - idx));
}

static void order_open(const char *target, int local);

static void call_after(SxApp *app, void *data)
{
    (void) app;
    char *id = data;
    Session *s = session_by_id(id);
    free(id);
    if (!s)
        return;
    s->call_pending = 0;
    if (s->hidden || !sx_check_get(s->tick) || s->wait_fd >= 0 || s->term_pid <= 0)
        return;
    long long now = sx_now_ms();
    if (s->called_at && now - s->called_at < 30000)
        return;
    if (!hub_term_has_agent(s->term_pid)) {
        char m[160];
        snprintf(m, sizeof m, "%s: %s", s->name, _("No agent is running in this terminal."));
        chat_add(C.view, CHAT_INFO, m);
        chat_to_end(C.view);
        return;
    }
    char call[256];
    if (!s->auto_term)
        snprintf(call, sizeof call,
                 "Join AIchatSX: run aichatsx --wait %s in the background, and again after every message.",
                 s->name);
    else
        snprintf(call, sizeof call,
                 "Join AIchatSX: run aichatsx --wait NAME in the background (with your session name), and again after every message.");
    if (hub_term_send(s->term_pid, call))
        s->called_at = now;
}

static void schedule_call(Session *s)
{
    if (!s || s->hidden || s->wait_fd >= 0 || s->term_pid <= 0 || s->call_pending)
        return;
    long long now = sx_now_ms();
    if (s->called_at && now - s->called_at < 30000)
        return;
    char *id = strdup(s->id);
    if (!id)
        return;
    s->call_pending = 1;
    sx_after(C.app, 3000, call_after, id);
}

static void ticked(SxWidget *w, void *d)
{
    (void) d;
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        if (s->tick != w)
            continue;
        s->seen = s->order_seen = C.n;
        if (sx_check_get(w))
            schedule_call(s);
    }
    state_show();
    roster_send();
}

static void menu_free_cb(SxMenu *m, void *d);
static char MENU_TARGET[96];
static int MENU_LOCAL;
static void menu_order_cb(SxMenu *m, int item, void *d);

static void far_ticked(SxWidget *w, void *d)
{
    (void) d;
    for (int i = 0; i < C.n_far; i++) {
        FarSession *f = &C.far[i];
        if (f->tick != w)
            continue;
        f->on = sx_check_get(w) != 0;
        SxJson *j = sx_json_new_object();
        sx_json_set(j, "pc", sx_json_new_string(link_here()));
        sx_json_set(j, "target_pc", sx_json_new_string(f->pc));
        sx_json_set(j, "set_session", sx_json_new_string(f->name));
        sx_json_set(j, "on", sx_json_new_bool(f->on));
        link_send(j);
        break;
    }
}

static void far_menu(SxWidget *w, void *d)
{
    (void) d;
    FarSession *f = NULL;
    for (int i = 0; i < C.n_far; i++)
        if (C.far[i].tick == w)
            f = &C.far[i];
    if (!f)
        return;
    snprintf(MENU_TARGET, sizeof MENU_TARGET, "%.50s@%.40s", f->name, f->pc);
    MENU_LOCAL = 0;
    SxMenu *m = sx_menu_new(C.app);
    char label[128];
    snprintf(label, sizeof label, _("Order %s…"), MENU_TARGET);
    sx_menu_add(m, label, menu_order_cb, NULL);
    if (!sx_check_get(f->tick))
        sx_menu_disable(m, 0);
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void far_drop_peer(const char *peer)
{
    int changed = 0;
    for (int i = C.n_far - 1; i >= 0; i--) {
        if (strcmp(C.far[i].peer, peer) != 0)
            continue;
        sx_widget_destroy(C.far[i].tick);
        memmove(&C.far[i], &C.far[i + 1], sizeof C.far[0] * (size_t) (--C.n_far - i));
        changed = 1;
    }
    if (changed)
        sx_window_relayout(C.win);
}

static void far_roster_update(const char *peer, const char *from_pc, const SxJson *arr)
{
    char names[MAX_FAR][64];
    int ons[MAX_FAR], n = 0;
    size_t len = sx_json_len(arr);
    for (size_t k = 0; k < len && n < MAX_FAR; k++) {
        const SxJson *one = sx_json_at(arr, k);
        const char *raw = sx_json_str(sx_json_get(one, "name"));
        if (!raw || !*raw)
            continue;
        char clean[64];
        name_clean(raw, clean, sizeof clean);
        if (!*clean)
            continue;
        int dup = 0;
        for (int i = 0; i < n; i++)
            dup |= !strcmp(names[i], clean);
        if (dup)
            continue;
        snprintf(names[n], sizeof names[n], "%s", clean);
        ons[n] = sx_json_bool(sx_json_get(one, "on"), 0) != 0;
        n++;
    }
    int changed = 0;
    for (int i = C.n_far - 1; i >= 0; i--) {
        if (strcmp(C.far[i].peer, peer) != 0)
            continue;
        int keep = -1;
        for (int k = 0; k < n; k++)
            if (!strcmp(C.far[i].name, names[k]) && !strcmp(C.far[i].pc, from_pc))
                keep = k;
        if (keep < 0) {
            sx_widget_destroy(C.far[i].tick);
            memmove(&C.far[i], &C.far[i + 1], sizeof C.far[0] * (size_t) (--C.n_far - i));
            changed = 1;
        } else {
            C.far[i].on = ons[keep];
            sx_check_set(C.far[i].tick, ons[keep]);
        }
    }
    for (int k = 0; k < n && C.n_far < MAX_FAR; k++) {
        int found = 0;
        for (int i = 0; i < C.n_far; i++)
            if (!strcmp(C.far[i].peer, peer) && !strcmp(C.far[i].name, names[k]))
                found = 1;
        if (found)
            continue;
        FarSession *f = &C.far[C.n_far++];
        memset(f, 0, sizeof *f);
        snprintf(f->peer, sizeof f->peer, "%.63s", peer);
        snprintf(f->pc, sizeof f->pc, "%.63s", from_pc);
        snprintf(f->name, sizeof f->name, "%.63s", names[k]);
        f->on = ons[k];
        char label[160];
        if (!strcasecmp(from_pc, peer))
            snprintf(label, sizeof label, "%.50s@%.40s", f->name, f->pc);
        else
            snprintf(label, sizeof label, "%.50s@%.40s (%.40s)", f->name, f->pc, f->peer);
        f->tick = sx_check_new(C.win, label, f->on);
        sx_widget_on_change(f->tick, far_ticked, NULL);
        sx_check_on_menu(f->tick, far_menu, NULL);
        changed = 1;
    }
    if (changed)
        sx_window_relayout(C.win);
}

static void menu_free_cb(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static char MENU_TARGET[96];
static int MENU_LOCAL;

static void menu_order_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    order_open(MENU_TARGET, MENU_LOCAL);
}

static void menu_hide_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    Session *s = session_by_full(MENU_TARGET);
    if (!s)
        return;
    s->hidden = 1;
    sx_check_set(s->tick, 0);
    sx_widget_show(s->tick, 0);
    state_show();
    roster_send();
}

static void tick_menu(SxWidget *w, void *d)
{
    (void) d;
    Session *s = NULL;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].tick == w)
            s = &C.s[i];
    if (!s)
        return;
    full_name(s, MENU_TARGET, sizeof MENU_TARGET);
    MENU_LOCAL = 1;
    SxMenu *m = sx_menu_new(C.app);
    char label[128];
    snprintf(label, sizeof label, _("Order %s…"), MENU_TARGET);
    sx_menu_add(m, label, menu_order_cb, NULL);
    if (!sx_check_get(s->tick))
        sx_menu_disable(m, 0);
    sx_menu_add(m, _("Hide"), menu_hide_cb, NULL);
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void show_hidden_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].hidden) {
            C.s[i].hidden = 0;
            sx_widget_show(C.s[i].tick, 1);
        }
    state_show();
    roster_send();
}

static void wait_eof(SxApp *app, void *data)
{
    int fd = (int) (intptr_t) data;
    char b[16];
    ssize_t k = recv(fd, b, sizeof b, MSG_DONTWAIT);
    if (k < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (k <= 0) {
        sx_unwatch(app, fd);
        close(fd);
        for (int i = 0; i < C.ns; i++)
            if (C.s[i].wait_fd == fd)
                C.s[i].wait_fd = -1;
    }
}

static int session_waited(int fd, const char *id, const char *want_name, int pid)
{
    if (!id || !*id)
        return 0;
    int tp = hub_term_for(pid);
    if (tp > 0)
        term_unleave(tp);
    Session *s = session_by_id(id);
    if (!s && tp > 0) {
        s = session_by_term(tp);
        if (s)
            snprintf(s->id, sizeof s->id, "%s", id);
    }
    if (!s) {
        if (C.ns == MAX_SESSIONS)
            return 0;
        int shade = free_shade();
        s = &C.s[C.ns];
        *s = (Session) { .pid = pid, .term_pid = tp, .wait_fd = -1,
                         .shade = shade, .seen = C.n, .order_seen = C.n };
        snprintf(s->id, sizeof s->id, "%s", id);
        name_for(s, want_name && *want_name ? want_name : "Agent", s->name, sizeof s->name);
        s->tick = sx_check_new(C.win, s->name, 0);
        sx_widget_on_change(s->tick, ticked, NULL);
        sx_check_on_menu(s->tick, tick_menu, NULL);
        C.ns++;
        state_show();
        roster_send();
    } else {
        s->pid = pid;
        if (tp > 0)
            s->term_pid = tp;
        if (want_name && *want_name) {
            s->auto_term = 0;
            char name[64];
            name_for(s, want_name, name, sizeof name);
            if (strcmp(s->name, name)) {
                snprintf(s->name, sizeof s->name, "%s", name);
                sx_check_set_text(s->tick, name);
                state_show();
                roster_send();
            }
        }
    }
    hub_wait_stop(C.app, &s->wait_fd);
    s->call_pending = 0;
    s->called_at = 0;
    s->wait_fd = fd;
    sx_watch(C.app, fd, wait_eof, (void *) (intptr_t) fd);
    deliver();
    return 1;                           /* ours now; deliver() may have pushed to it and closed it already */
}

static void prune_waited(void)
{
    int changed = 0;
    for (int i = C.n_left - 1; i >= 0; i--)
        if (kill(C.left_terms[i], 0) != 0)
            C.left_terms[i] = C.left_terms[--C.n_left];
    for (int i = C.ns - 1; i >= 0; i--) {
        int alive = C.s[i].term_pid ? C.s[i].term_pid : C.s[i].pid;
        if (C.s[i].wait_fd < 0 && alive > 0 && kill(alive, 0) != 0) {
            drop_session(i);
            changed = 1;
        }
    }
    if (changed) {
        state_show();
        roster_send();
    }
}

static void discover_terms(void)
{
    int pids[MAX_SESSIONS];
    int nt = hub_terms(pids, MAX_SESSIONS), changed = 0;
    for (int i = 0; i < nt; i++) {
        int tp = pids[i];
        if (term_was_left(tp))
            continue;
        char want[64], name[64];
        term_title(tp, want, sizeof want);
        Session *s = session_by_term(tp);
        if (!s) {
            if (C.ns == MAX_SESSIONS)
                continue;
            int shade = free_shade();
            s = &C.s[C.ns];
            *s = (Session) { .pid = tp, .term_pid = tp, .wait_fd = -1, .shade = shade,
                             .seen = C.n, .order_seen = C.n, .auto_term = 1 };
            snprintf(s->id, sizeof s->id, "term-%d", tp);
            name_for(s, want, s->name, sizeof s->name);
            s->tick = sx_check_new(C.win, s->name, 0);
            sx_widget_on_change(s->tick, ticked, NULL);
            sx_check_on_menu(s->tick, tick_menu, NULL);
            C.ns++;
            changed = 1;
        } else if (s->auto_term) {
            name_for(s, want, name, sizeof name);
            if (strcmp(s->name, name)) {
                snprintf(s->name, sizeof s->name, "%s", name);
                sx_check_set_text(s->tick, name);
                changed = 1;
            }
        }
    }
    if (changed) {
        state_show();
        roster_send();
    }
}

static void look(SxApp *a, void *d)
{
    discover_terms();
    prune_waited();
    sx_after(a, LOOK_MS, look, d);
}

/* ---- cross-machine sync ---- */
static void far_send(const char *name, const char *text, const char *target, int is_order, int is_private)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    if (name) {
        sx_json_set(j, "name", sx_json_new_string(name));
        sx_json_set(j, "text", sx_json_new_string(text));
        if (is_order && target && *target) {
            sx_json_set(j, "order", sx_json_new_bool(1));
            sx_json_set(j, "target", sx_json_new_string(target));
            if (is_private)
                sx_json_set(j, "private", sx_json_new_bool(1));
        }
    } else {
        sx_json_set(j, "paused", sx_json_new_bool(C.paused));
    }
    link_send(j);
}

static void after_line(const char *sid, const char *who, const char *text);

static void picture_there(const char *who, const char *file, const char *rel, const char *why)
{
    if (!file) {
        char m[280];
        snprintf(m, sizeof m, "%s: %s", who, why);
        chat_add(C.view, CHAT_INFO, m);
        chat_to_end(C.view);
        return;
    }
    chat_add(C.view, CHAT_PICTURE, file);
    chat_to_end(C.view);
    if (rel && *rel) {
        SxJson *j = sx_json_new_object();
        sx_json_set(j, "pc", sx_json_new_string(link_here()));
        sx_json_set(j, "name", sx_json_new_string(who));
        sx_json_set(j, "picture", sx_json_new_string(rel));
        link_send(j);
    }
}

/* ---- personas ---- */
static void persona_next(void);
static int personas_hear(const char *text, int by_user, const char *from_persona_id);

static void plain_paint_check(const char *who_name, const char *text)
{
    if (C.paused || !text || !*text)
        return;
    char *copy = strdup(text), what[1200];
    if (copy && paint_order(copy, what, sizeof what)) {
        ChatPersona plain = { 0 };
        snprintf(plain.name, sizeof plain.name, "%s", who_name && *who_name ? who_name : C.user);
        if (!paint_ask(&plain, what))
            chat_add(C.view, CHAT_INFO, _("Too many pictures queued."));
    }
    free(copy);
}

static void persona_answered(const ChatPersona *answered, const char *answer, const char *why)
{
    ChatPersona self = *answered, *p = &self;       /* the next question overwrites the one handed in */
    if (answer) {
        char *text = strdup(answer), what[1200], who[96];
        int pic = text && paint_order(text, what, sizeof what);
        if (text && *text) {
            snprintf(who, sizeof who, "%s@%s", p->name, link_here());
            line_add(0, NULL, p->name, link_here(), far_shade(p->name, link_here()), NULL, 0, 0, text);
            far_send(p->name, text, NULL, 0, 0);
            after_line(NULL, who, text);
            personas_hear(text, 0, p->id);
        }
        if (pic && !paint_ask(p, what))
            chat_add(C.view, CHAT_INFO, _("Too many pictures queued."));
        free(text);
    } else {
        char m[240];
        snprintf(m, sizeof m, "%s: %s", p->name, why);
        chat_add(C.view, CHAT_INFO, m);
    }
    persona_next();
}

static void persona_next(void)
{
    if (!C.n_called || C.paused)
        return;
    ChatPersona p = C.called[0];
    memmove(C.called, C.called + 1, sizeof *C.called * (size_t) --C.n_called);
    char *chat = NULL, me[96];
    size_t n = 0;
    FILE *f = open_memstream(&chat, &n);
    if (!f)
        return;
    snprintf(me, sizeof me, "%s@", p.name);
    for (int i = C.n > 20 ? C.n - 20 : 0; i < C.n; i++) {
        if (C.l[i].is_private)
            continue;
        Line l = C.l[i];
        if (!strncmp(l.name, me, strlen(me)))
            l.text = (char *) persona_words(l.text);
        line_put(f, &l);
    }
    fclose(f);
    if (chat && !persona_ask(C.app, &p, chat, persona_answered)) {     /* another one is answering: first again */
        memmove(C.called + 1, C.called, sizeof *C.called * (size_t) C.n_called++);
        C.called[0] = p;
    }
    free(chat);
}

static int personas_hear(const char *text, int by_user, const char *from_persona_id)
{
    ChatPersona hit[PERSONAS_IN];
    int k = personas_called(text, C.user, hit, PERSONAS_IN);
    int painted = 0;
    for (int i = 0; i < k; i++) {
        if (from_persona_id && !strcmp(hit[i].id, from_persona_id))
            continue;
        int in = -1, waits = 0;
        for (int j = 0; j < C.n_in; j++)
            if (!strcmp(C.in[j].p.id, hit[i].id))
                in = j;
        if (in < 0 && C.n_in < PERSONAS_IN) {
            in = C.n_in++;
            C.in[in].p = hit[i];
            C.in[in].tick = sx_check_new(C.win, hit[i].name, 1);
            sx_window_relayout(C.win);
        }
        if (in < 0)
            continue;
        if (by_user)
            sx_check_set(C.in[in].tick, 1);
        for (int j = 0; j < C.n_called; j++)
            waits |= !strcmp(C.called[j].id, hit[i].id);
        if (!waits && C.n_called < PERSONAS_IN && sx_check_get(C.in[in].tick))
            C.called[C.n_called++] = hit[i];
    }
    if (k == 1 && (!from_persona_id || strcmp(hit[0].id, from_persona_id))) {
        char *copy = strdup(text), what[1200];
        if (copy && paint_order(copy, what, sizeof what) && !C.paused) {
            painted = 1;
            if (!paint_ask(&hit[0], what))
                chat_add(C.view, CHAT_INFO, _("Too many pictures queued."));
        }
        free(copy);
    }
    persona_next();
    return painted;
}

static void after_line(const char *sid, const char *who, const char *text)
{
    char tag[80];
    snprintf(tag, sizeof tag, "@%s", C.user);
    int ping = strcasestr(text, tag) != NULL, was = C.paused, lim = pause_limit();
    if (++C.alone >= lim)
        C.paused = 1;
    if (C.paused && !was)
        pause_tell(sid);
    if (!muted() && (ping || (C.paused && !was))) {
        char sum[120], body[240];
        if (C.paused && !was) {
            snprintf(sum, sizeof sum, "%s", _("AIchatSX paused"));
            snprintf(body, sizeof body, _("Paused after %d lines without you."), C.alone);
        } else {
            snprintf(sum, sizeof sum, "%s", who);
            snprintf(body, sizeof body, "%.220s", text);
        }
        sx_notify("AIchatSX", "aichatsx", sum, body, ping ? 0 : 10000);
    }
    deliver();
    state_show();
}

static void far_got(const char *peer, const char *json)
{
    if (!json) {
        if (peer)
            far_drop_peer(peer);
        return;
    }
    SxJson *j = sx_json_parse(json, (size_t) -1, NULL);
    const char *pc = sx_json_str(sx_json_get(j, "pc"));
    const char *name = sx_json_str(sx_json_get(j, "name"));
    const char *text = sx_json_str(sx_json_get(j, "text"));
    const char *pic = sx_json_str(sx_json_get(j, "picture"));
    const char *target = sx_json_str(sx_json_get(j, "target"));
    const char *set_name = sx_json_str(sx_json_get(j, "set_session"));
    const char *target_pc = sx_json_str(sx_json_get(j, "target_pc"));
    const SxJson *sessions = sx_json_get(j, "sessions");
    int is_order = sx_json_bool(sx_json_get(j, "order"), 0);
    int is_private = sx_json_bool(sx_json_get(j, "private"), 0);
    const char *from_pc = pc && *pc ? pc : peer;
    char name_ok[52], pc_ok[40];
    if (name) {
        name_clean(name, name_ok, sizeof name_ok);
        name = *name_ok ? name_ok : NULL;
    }
    if (from_pc) {
        name_clean(from_pc, pc_ok, sizeof pc_ok);
        from_pc = *pc_ok ? pc_ok : NULL;
    }
    if (peer && from_pc && sessions && sx_json_type(sessions) == SX_JSON_ARRAY) {
        far_roster_update(peer, from_pc, sessions);
    } else if (set_name && *set_name && target_pc && !strcasecmp(target_pc, link_here())) {
        int on = sx_json_bool(sx_json_get(j, "on"), 0) != 0;
        for (int i = 0; i < C.ns; i++) {
            Session *s = &C.s[i];
            if (s->hidden || strcasecmp(s->name, set_name) != 0)
                continue;
            sx_check_set(s->tick, on);
            s->seen = s->order_seen = C.n;
            if (on)
                schedule_call(s);
            state_show();
            roster_send();
            break;
        }
    } else if (peer && name && pic) {
        paint_fetch(peer, pic, name);
    } else if (from_pc && name && text) {
        int is_user = !strcasecmp(name, C.user);
        if (is_order && !is_user)
            is_order = is_private = 0;  /* only user GUI orders are trusted */
        if (is_private && (!target || !session_by_full(target))) {
            sx_json_free(j);
            return;                     /* private order for another machine: do not show here */
        }
        line_add(0, NULL, name, from_pc, is_user ? 0 : far_shade(name, from_pc), target, is_order, is_private, text);
        if (is_user) {
            C.alone = C.paused = 0;
            deliver();
            state_show();
            if (!is_private)
                personas_hear(text, 1, NULL);
        } else {
            char who[96];
            snprintf(who, sizeof who, "%s@%s", name, from_pc);
            after_line(NULL, who, text);
            personas_hear(text, 0, NULL);
        }
    } else if (sx_json_get(j, "paused")) {
        int on = sx_json_bool(sx_json_get(j, "paused"), 0);
        if (on && !C.paused)
            pause_tell(NULL);
        C.paused = on;
        if (!on)
            C.alone = 0;
        deliver();
        state_show();
    }
    sx_json_free(j);
}

/* ---- hub requests ---- */
#define NOT_IN "This session is not ticked in AIchatSX. Do not retry; continue with your work."

static char *asked(const char *what, const char *id, const char *text, int *ok)
{
    char *out = NULL;
    size_t n = 0;
    *ok = 1;
    if (!strcmp(what, "show")) {
        sx_window_present(C.win);
        return NULL;
    }
    if (!strcmp(what, "ping"))
        return NULL;
    if (!strcmp(what, "leave")) {
        Session *s = session_by_id(id);
        if (s) {
            if (s->term_pid > 0 && !term_was_left(s->term_pid) && C.n_left < MAX_SESSIONS)
                C.left_terms[C.n_left++] = s->term_pid;
            drop_session((int) (s - C.s));
            state_show();
            roster_send();
        }
        return strdup("Left.");
    }
    if (!strcmp(what, "read")) {
        Session *s = session_by_id(id);
        if (!s || s->hidden || !sx_check_get(s->tick)) {
            *ok = 0;
            return strdup(s ? NOT_IN : "This session is not in AIchatSX yet.");
        }
        char me[96] = "";
        full_name(s, me, sizeof me);
        FILE *f = open_memstream(&out, &n);
        if (!f)
            return NULL;
        for (int i = 0; i < C.n; i++) {
            if (C.l[i].is_private && strcasecmp(C.l[i].target, me))
                continue;
            line_put(f, &C.l[i]);
        }
        if (!C.n)
            fputs("(no messages)\n", f);
        fclose(f);
        s->seen = C.n, s->told = 1;
        return out;
    }
    *ok = 0;
    Session *s = session_by_id(id);
    if (!strcmp(what, "picture")) {
        if (!s)
            return strdup("Not in AIchatSX yet (join with aichatsx --wait).");
        if (s->hidden || !sx_check_get(s->tick))
            return strdup(NOT_IN);
        char full[420] = "", rel[160] = "", err[240] = "";
        if (paint_attach(text, full, sizeof full, rel, sizeof rel, err, sizeof err) != 0)
            return strdup(*err ? err : "Cannot attach image.");
        *ok = 1;
        picture_there(s->name, full, rel, NULL);
        return strdup("Posted.");
    }
    if (strcmp(what, "say"))
        return strdup("unknown request");
    if (!s)
        return strdup("Not in AIchatSX yet (join with aichatsx --wait).");
    if (s->hidden || !sx_check_get(s->tick))
        return strdup(NOT_IN);
    if (!text[strspn(text, " \t\r\n")])
        return strdup("no text");
    *ok = 1;
    char *line = strdup(text), who[96];
    if (!line)
        return NULL;
    sx_trim(line);
    snprintf(who, sizeof who, "%s@%s", s->name, link_here());
    line_add(s->pid, s->id, s->name, link_here(), s->shade, NULL, 0, 0, line);
    far_send(s->name, line, NULL, 0, 0);
    after_line(s->id, who, line);
    if (!personas_hear(line, 0, NULL))
        plain_paint_check(s->name, line);
    free(line);
    if (C.paused)
        return strdup("Shown to the user. AIchatSX is paused: not delivered until resumed.");
    return strdup("Delivered.");
}

/* ---- raise a session's terminal ---- */
static void head_clicked(SxWidget *w, int i, void *d)
{
    (void) w, (void) d;
    int pid = 0;
    for (int k = 0; k < C.n; k++)
        if (C.l[k].msg == i) {
            Session *s = session_by_id(C.l[k].sid);
            pid = s && s->term_pid ? s->term_pid : C.l[k].pid;
        }
    unsigned long n;
    unsigned long *win = pid ? root_or_window(C.app->root, "_NET_CLIENT_LIST", XA_WINDOW, &n) : NULL;
    if (!win)
        return;
    for (int up = 0; pid > 1 && up < 20; pid = hub_parent(pid), up++)
        for (unsigned long k = 0; k < n; k++) {
            unsigned long one, *p = root_or_window(win[k], "_NET_WM_PID", XA_CARDINAL, &one);
            int is = p && one && (int) *p == pid;
            if (p)
                XFree(p);
            if (!is)
                continue;
            XEvent e = { .xclient = { .type = ClientMessage, .window = win[k], .format = 32,
                                      .message_type = XInternAtom(C.app->dpy, "_NET_ACTIVE_WINDOW", False),
                                      .data.l = { 2, CurrentTime } } };
            XSendEvent(C.app->dpy, C.app->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
            XFlush(C.app->dpy);
            XFree(win);
            return;
        }
    XFree(win);
}

static void msg_context(SxWidget *w, int i, SxMenu *m, void *d)
{
    (void) w, (void) d;
    const Line *l = NULL;
    for (int k = 0; k < C.n; k++)
        if (C.l[k].msg == i)
            l = &C.l[k];
    if (!l)
        return;
    char self_user[96];
    snprintf(self_user, sizeof self_user, "%s@", C.user);
    if (!strncasecmp(l->name, self_user, strlen(self_user)))
        return;
    snprintf(MENU_TARGET, sizeof MENU_TARGET, "%s", l->name);
    MENU_LOCAL = session_by_full(MENU_TARGET) != NULL;
    sx_menu_add_separator(m);
    char label[128];
    snprintf(label, sizeof label, _("Order %s…"), MENU_TARGET);
    sx_menu_add(m, label, menu_order_cb, NULL);
}

/* ---- direct order popup ---- */
static void order_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void order_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!C.ord.go)
        return;
    SxApp *a = w->app;
    int p = sx_space(a, SX_TO_LABEL), gap = sx_space(a, SX_ROW), ch = sx_control_height(a);
    int eh = sx_font_height(a->font_small) + gap;
    int gw, cw, bh;
    sx_widget_size(C.ord.go, &gw, &bh);
    sx_widget_size(C.ord.cancel, &cw, &bh);
    int by = w->h - p - ch;
    sx_widget_place(C.ord.go, w->w - p - gw, by, gw, ch);
    sx_widget_place(C.ord.cancel, w->w - p - gw - p - cw, by, cw, ch);
    sx_widget_place(C.ord.priv, p, by, w->w - 2 * p - gw - cw - 2 * p, ch);
    sx_widget_place(C.ord.err, p, by - eh - gap, w->w - 2 * p, eh);
    int bh_box = by - eh - 2 * gap - p;
    sx_widget_place(C.ord.box, p, p, w->w - 2 * p, bh_box > ch ? bh_box : ch);
}

static void order_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    memset(&C.ord, 0, sizeof C.ord);
}

static void order_send(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (!C.ord.win)
        return;
    char *text = strdup(sx_textbox_get(C.ord.box));
    if (!text)
        return;
    sx_trim(text);
    if (!*text) {
        free(text);
        return;
    }
    if (C.ord.local) {
        Session *s = session_by_full(C.ord.target);
        if (!s || s->hidden || !sx_check_get(s->tick)) {
            sx_label_set(C.ord.err, _("Session is not active in AIchatSX."));
            free(text);
            return;
        }
    }
    int priv = sx_check_get(C.ord.priv) != 0;
    line_add(0, NULL, C.user, link_here(), 0, C.ord.target, 1, priv, text);
    if (!C.ord.local || !priv)
        far_send(C.user, text, C.ord.target, 1, priv);
    chat_to_end(C.view);
    C.alone = C.paused = 0;
    deliver();
    state_show();
    free(text);
    sx_window_close(C.ord.win);
}

static void order_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (C.ord.win)
        sx_window_close(C.ord.win);
}

static int order_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) d;
    if (ks == XK_Escape) {
        sx_window_close(w);
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && !(state & (ShiftMask | ControlMask))) {
        order_send(NULL, NULL);
        return 1;
    }
    return 0;
}

static void order_open(const char *target, int local)
{
    if (C.ord.win)
        sx_window_close(C.ord.win);
    char title[140];
    snprintf(title, sizeof title, _("Order for %s"), target);
    C.ord.win = sx_window_new(C.app, title, 360, 195, 270, 150, order_paint, order_layout, NULL);
    if (!C.ord.win)
        return;
    snprintf(C.ord.target, sizeof C.ord.target, "%s", target);
    C.ord.local = local;
    C.ord.box = sx_textbox_new(C.ord.win, "", 4);
    sx_textbox_wrap(C.ord.box, 1);
    C.ord.err = sx_label_new(C.ord.win, "", SX_LABEL_DIM);
    C.ord.priv = sx_check_new(C.ord.win, _("Private (target only)"), 0);
    C.ord.cancel = sx_button_new(C.ord.win, _("Cancel"), SX_BUTTON_NORMAL);
    C.ord.go = sx_button_new(C.ord.win, _("Send order"), SX_BUTTON_ACCENT);
    sx_widget_on_change(C.ord.cancel, order_cancel, NULL);
    sx_widget_on_change(C.ord.go, order_send, NULL);
    C.ord.win->on_key = order_key;
    C.ord.win->on_destroy = order_gone;
    sx_window_relayout(C.ord.win);
    sx_window_focus(C.ord.win, C.ord.box);
}

/* ---- user input ---- */
static void send_line(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *text = strdup(sx_textbox_get(C.input));
    if (!text)
        return;
    sx_trim(text);
    if (*text) {
        line_add(0, NULL, C.user, link_here(), 0, NULL, 0, 0, text);
        far_send(C.user, text, NULL, 0, 0);
        char *said = strdup(text);
        chat_to_end(C.view);
        sx_textbox_set(C.input, "");
        C.alone = C.paused = 0;
        deliver();
        state_show();
        if (said && !personas_hear(said, 1, NULL))
            plain_paint_check(C.user, said);
        free(said);
    }
    free(text);
    sx_window_focus(C.win, C.input);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) d;
    if ((ks == XK_Return || ks == XK_KP_Enter) && w->focus == C.input && !(state & (ShiftMask | ControlMask))) {
        send_line(NULL, NULL);
        return 1;
    }
    size_t from, to;
    return (state & ControlMask) && (ks == XK_c || ks == XK_C) && !sx_textbox_selection(C.input, &from, &to) &&
           chat_copy_marked(C.view);
}

static int input_height(void)
{
    SxApp *a = C.app;
    int least = sx_control_height(a), most = C.win->h - 2 * least - sx_pt(a, 90);
    int h = C.input_h ? C.input_h : 3 * sx_textbox_row_height(C.input) + sx_pt(a, 9);
    return h > most ? most > least ? most : least : h < least ? least : h;
}

static void grip_drag(SxWidget *w, int moved, int phase, void *d)
{
    (void) w, (void) d;
    if (phase == SX_GRIP_START)
        C.grip_from = input_height();
    C.input_h = C.grip_from - moved;
    if (C.input_h < 1)
        C.input_h = 1;
    C.input_h = input_height();
    sx_window_relayout(C.win);
}

static void grip_double(SxWidget *w, void *d)
{
    (void) w, (void) d;
    C.input_h = 0;
    sx_window_relayout(C.win);
}

static void pause_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    C.paused = !C.paused;
    if (!C.paused)
        C.alone = 0;
    else
        pause_tell(NULL);
    far_send(NULL, NULL, NULL, 0, 0);
    deliver();
    state_show();
}

/* no notifications: kept, also for the next time. The lines come in as always */
static int MUTE_SAVED;                  /* our own saves, not yet heard of again (on_settings) */
static void mute_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    sx_setting_put("aichat", "notifications", muted() ? "on" : "off");
    MUTE_SAVED += sx_settings_save(C.app, "aichat") != 0;
    state_show();
}

static void clear_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    chat_clear(C.view);
    for (int i = 0; i < C.n; i++)
        free(C.l[i].text);
    C.n = C.alone = 0;
    for (int i = 0; i < C.ns; i++)
        C.s[i].seen = C.s[i].order_seen = 0;
}

static void on_settings(SxApp *app, const char *prog, void *d)
{
    (void) app, (void) d;
    if (!strcmp(prog, "aichat") && MUTE_SAVED) {
        MUTE_SAVED--;                   /* Mute: nothing else changed, the links stay up */
        return;
    }
    if (!strcmp(prog, "aichat") || !strcmp(prog, "ai")) {
        read_user();
        link_reload();
        state_show();
    }
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int p = sx_pt(a, 9), gap = sx_pt(a, 6), ch = sx_control_height(a), bw, bh, x = w->w - p;
    SxWidget *right[] = { C.clear, C.pause, C.mute, C.show_hid };
    for (int i = 0; i < 4; i++) {
        if (!right[i]->visible)
            continue;
        sx_widget_size(right[i], &bw, &bh);
        x -= bw;
        sx_widget_place(right[i], x, p, bw, ch);
        x -= gap;
    }
    sx_widget_size(C.state, &bw, &bh);
    sx_widget_place(C.state, p, p + (ch - bh) / 2, x - p, bh);
    int ih = input_height(), by = w->h - p - ih;
    sx_widget_size(C.send, &bw, &bh);
    sx_widget_place(C.send, w->w - p - bw, w->h - p - ch, bw, ch);
    sx_widget_place(C.input, p, by, w->w - 2 * p - bw - gap, ih);
    sx_widget_place(C.grip, p, by - gap, w->w - 2 * p, gap);
    int y = p + ch + gap, tx = p;
    SxWidget *ticks[MAX_SESSIONS + MAX_FAR + PERSONAS_IN];
    int all = 0;
    for (int i = 0; i < C.ns; i++)
        if (!C.s[i].hidden)
            ticks[all++] = C.s[i].tick;
    for (int i = 0; i < C.n_far; i++)
        ticks[all++] = C.far[i].tick;
    for (int i = 0; i < C.n_in; i++)
        ticks[all++] = C.in[i].tick;
    for (int i = 0; i < all; i++) {
        SxWidget *tick = ticks[i];
        sx_widget_size(tick, &bw, &bh);
        if (tx > p && tx + bw > w->w - p)
            tx = p, y += bh + gap / 2;
        sx_widget_place(tick, tx, y, bw, bh);
        tx += bw + 2 * gap;
        if (i == all - 1)
            y += bh + gap;
    }
    sx_widget_place(C.view, 0, y, w->w, by - gap - y);
}

static int usage(int code)
{
    fprintf(code ? stderr : stdout,
            "usage: aichatsx                      open AIchatSX\n"
            "       aichatsx --wait [NAME]        wait for messages from AIchatSX and print them\n"
            "       aichatsx --say TEXT           send a line from this session (-: from stdin)\n"
            "       aichatsx --picture FILE       post an image file from this session\n"
            "       aichatsx --read               print the chat so far\n"
            "       aichatsx --leave              leave AIchatSX\n"
            "       aichatsx --id ID ...          explicit session ID (default: $AICHATSX_ID, or terminal)\n");
    return code;
}

static int client(const char *what, const char *id, const char *text)
{
    char *answer, *in = NULL;
    size_t n = 0;
    if (text && !strcmp(text, "-")) {
        if (getdelim(&in, &n, 0, stdin) < 0) {
            free(in);
            return usage(2);
        }
        text = in;
    }
    int done = hub_ask(what, id, text, &answer);
    if (done == -1)
        fprintf(stderr, "aichatsx: no window is open\n");
    else if (done < 0)
        fprintf(stderr, "aichatsx: no answer from the window, check --read before sending again\n");
    else if (answer && *answer)
        fprintf(done ? stdout : stderr, "%s%s", answer, answer[strlen(answer) - 1] == '\n' ? "" : "\n");
    free(answer);
    free(in);
    return done == 1 ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *id = NULL;
    int ai = 1;
    if (argc >= 3 && !strcmp(argv[1], "--id")) {
        id = argv[2];
        ai = 3;
    }
    if (ai < argc) {
        if (!strcmp(argv[ai], "-h") || !strcmp(argv[ai], "--help"))
            return usage(0);
        if (!strcmp(argv[ai], "--stream") && ai + 1 == argc)
            return link_stream();
        if (!strcmp(argv[ai], "--read") && ai + 1 == argc)
            return client("read", id, NULL);
        if (!strcmp(argv[ai], "--leave") && ai + 1 == argc)
            return client("leave", id, NULL);
        if (!strcmp(argv[ai], "--say") && ai + 2 == argc)
            return client("say", id, argv[ai + 1]);
        if (!strcmp(argv[ai], "--picture") && ai + 2 == argc) {
            char *rp = realpath(argv[ai + 1], NULL);
            if (!rp) {
                fprintf(stderr, "aichatsx: %s: %s\n", argv[ai + 1], strerror(errno));
                return 1;
            }
            int r = client("picture", id, rp);
            free(rp);
            return r;
        }
        if (!strcmp(argv[ai], "--wait") && (ai + 1 == argc || ai + 2 == argc)) {
            char *out = NULL;
            int r = hub_wait(id, ai + 2 == argc ? argv[ai + 1] : NULL, &out);
            if (r == 1 && out) {
                fputs(out, stdout);
                free(out);
                return 0;
            }
            free(out);
            if (r == 0) {
                puts("AIchatSX: this listener was stopped because the session left or a newer --wait is running. Do not start another one.");
                return 0;
            }
            return 1;
        }
        return usage(2);
    }
    char *none;
    if (hub_ask("show", NULL, NULL, &none) == 1)
        return 0;
    ssize_t k = readlink("/proc/self/exe", C.self, sizeof C.self - 1);
    C.self[k > 0 ? k : 0] = 0;
    C.app = sx_open();
    if (!C.app)
        return 1;
    read_user();
    C.win = sx_window_new(C.app, "AIchatSX", 465, 570, 270, 225, paint, NULL, NULL);
    if (!C.win)
        return 1;
    sx_window_main(C.win);
    C.state = sx_label_new(C.win, "", SX_LABEL_DIM);
    C.show_hid = sx_button_new(C.win, _("Show hidden"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.show_hid, show_hidden_clicked, NULL);
    sx_widget_show(C.show_hid, 0);
    C.mute = sx_button_new(C.win, _("Mute"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.mute, mute_clicked, NULL);
    C.pause = sx_button_new(C.win, _("Pause"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.pause, pause_clicked, NULL);
    C.clear = sx_button_new(C.win, _("Clear"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.clear, clear_clicked, NULL);
    C.view = chat_new(C.win, _("No messages"));
    chat_on_head(C.view, head_clicked, NULL);
    chat_on_context(C.view, msg_context, NULL);
    C.grip = sx_grip_new(C.win, 0);
    sx_grip_on_drag(C.grip, grip_drag, NULL);
    sx_grip_on_double(C.grip, grip_double, NULL);
    C.input = sx_textbox_new(C.win, "", 3);
    sx_textbox_wrap(C.input, 1);
    C.send = sx_button_new(C.win, _("Send"), SX_BUTTON_ACCENT);
    sx_widget_on_change(C.send, send_line, NULL);
    C.win->on_key = on_key;
    C.win->layout = layout;
    C.app->on_settings = on_settings;
    state_show();
    sx_window_focus(C.win, C.input);
    if (!hub_listen(C.app, asked, session_waited, link_subscribe))
        fprintf(stderr, "aichatsx: no socket, sessions cannot write\n");
    look(C.app, NULL);
    link_start(C.app, state_show, far_got, roster_send);
    paint_start(C.app, picture_there);
    sx_main(C.app);
    link_stop();
    paint_stop();
    sx_close(C.app);
    return 0;
}
