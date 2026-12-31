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
 * - Installed AIcoveSX personas can be called with @name (and @name picture: ...), on every machine that has
 *   one of that name, or with @name@machine on that one only.
 * - Other machines from slynxsys → AI → Machines link automatically via ssh.
 * - Rooms, one tab each: a session, a persona and a line belong to one of them, and a line never leaves it.
 *   Only the user puts a session into a room. Between machines a room is its name; the first one is "" there
 *   (and in the settings), and what's said in another one goes under keys 0.5.6 doesn't know ("said",
 *   "room_picture", "room_paused"), or it would show it in its only room.
 * - Beside a file in slynxedit (AI mode): aichatsx --code KEY --into WINDOW --dir FOLDER, KEY the PID of that slynxedit.
 *   One room on a socket of its own, no other machines, no phone. Invite… brings sessions and personas in; one of the
 *   sessions has the pen: only its proposals go to slynxedit (--files, --get, --suggest).
 * - No history on disk: closing the window purges the rooms. */
#define _GNU_SOURCE
#include "chat.h"
#include "code.h"
#include "droid.h"
#include "hub.h"
#include "link.h"
#include "paint.h"
#include "personas.h"
#include "tools.h"
#include "../aicovesx/persona.h"
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SHADES 10                   /* sx_tag_colour's; 0, the accent, is the user's */
#define MAX_SESSIONS 16
#define MAX_FAR 32
#define PERSONAS_IN 24
#define MAX_FAR_PERSONAS 200
#define MAX_ROOMS 12
#define ROOM_NAME 40
#define LOOK_MS 4000

typedef struct {
    int id;                         /* never used twice in a run: lines and sessions carry it */
    char name[ROOM_NAME];           /* "" the first one */
    SxWidget *view;
    long long made;                 /* when it got its name: seconds since 1970, by the clock of who made it */
    int paused, alone;
    long long paused_at;            /* when paused or resumed last; 0: never */
    long long said_at, cleared_at;  /* its newest line, the last Clear */
} Room;

#define MOST_FILES 8
typedef struct {
    char *v[MOST_FILES];            /* full paths */
    int n;
} Files;

typedef struct {
    int room;
    int pid;                        /* waiting session's parent PID; 0: user or remote */
    char sid[80];                   /* sender session id ("" for user/remote/persona) */
    char name[96], at[8];           /* name@host, HH:MM */
    char target[96];                /* non-empty: direct order from GUI to this name@host */
    int is_order, is_private, term_sent;
    int msg;                        /* index in chat widget */
    int nr, shade;                  /* nr: counted over lines and pictures, for the phone */
    char *text;
    char *about;                    /* which message a click on the pencil or the eye meant: for our sessions only */
    char *files;                    /* the user's dropped files: their paths, a line each, for our sessions only */
    int quiet;                      /* only for our sessions: a picture of the user's from a linked machine, here now */
} Line;

typedef struct {
    int room;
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
    int drop, order_drop;           /* lines_drop: how many of the seen ones went */
    int call_pending;               /* 1: delayed tick-to-call timer already scheduled */
    long long called_at;            /* sx_now_ms() when tick invited this terminal to join */
    SxWidget *tick;
} Session;

typedef struct {
    char peer[64], pc[64], name[64];
    int on, room;
    SxWidget *tick;
} FarSession;

typedef struct {
    char peer[64], pc[64];
    ChatPersona p;                  /* id: what follows the @ */
} FarPersona;

typedef struct {
    SxWindow *win;
    SxWidget *box, *priv, *cancel, *go, *err;
    char target[96];                /* name@host */
    int local;                      /* 1: on this machine */
} OrderDlg;

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *tabs, *more, *machines, *personas, *state, *show_hid, *stop_all, *mute, *pause, *clear, *grip, *input, *send;
    int input_h, grip_from;
    Room room[MAX_ROOMS];
    int n_rooms, open, last_room;   /* open: its index; last_room: the last id given */
    Line *l;
    int n, cap;
    Session s[MAX_SESSIONS];
    int ns;
    FarSession far[MAX_FAR];
    int n_far;
    FarPersona far_p[MAX_FAR_PERSONAS];
    int n_far_p;
    ChatPersona mine[MOST_PERSONAS];    /* this machine's, as the others know them */
    int n_mine;
    char self[PATH_MAX];
    char user[64];
    struct InRoom {
        ChatPersona p;
        int room;
        SxWidget *tick;
    } in[PERSONAS_IN];
    int n_in;
    struct Called {
        ChatPersona p;
        int room, by_user, painted;     /* painted: the line that called it was a picture order */
    } called[PERSONAS_IN];
    int n_called, asking, asked_by_user, asked_painted;     /* asking: the room of the persona that's answering */
    OrderDlg ord;
    int left_terms[MAX_SESSIONS];   /* slynxterm PIDs that ran --leave (don't re-add automatically) */
    int n_left;
} C;

static struct {
    char *text;                     /* the user's line that waits (hold), NULL none */
    int room, timer;
    long msg;                       /* its place in the room's view (chat_id) */
    Files files;                    /* going along with it */
} HELD;

static struct {
    Files f;                        /* dropped onto the window: they go with the next line */
    SxWidget *tag[MOST_FILES];      /* above the input line; a click removes the file */
} ADD;

/* the chat of a slynxedit window (--code) */
#define MOST_BASES 128
#define CONTEXT 8192                    /* a model that does not say how much it holds */
#define TALK_TOKENS 1200                /* an answer in words */
#define BASES_EACH 5                    /* of one file for one session */
static struct {
    int key;                        /* 0: the usual AIchatSX */
    char dir[PATH_MAX];             /* the project's folder */
    char pen[80];                   /* the session whose proposals slynxedit gets, "" nobody */
    int work;                       /* what a click on a message started: CHAT_A_WRITE, CHAT_A_CHECK, 0 nothing */
    char worker[80], pen_was[80];   /* the session at it; who had the pen before the click */
    char *clicked;                  /* that message's words, for a persona */
    char about[700];                /* …and what it means, for the sessions */
    long work_msg, work_line;       /* that message; the line the click wrote (chat_id) */
    long long work_at;              /* when it was clicked (a double click is one) */
    char proposed[256];             /* the files with proposed changes not decided yet, "" none: nothing to check */
    int said_work;                  /* the line being sent now is a click's */
    struct {                        /* what a persona is at (its answer takes a while) */
        ChatPersona p;
        CodeAsk a;                      /* its texts are ours (code_done frees them) */
        char path[PATH_MAX], copy[PATH_MAX];    /* the file; slynxedit's copy of the text it got */
        int action, running;
        long line;                      /* the click's line: another one by now, and the answer is for nobody */
    } job;
    int context, context_known;     /* the model's tokens, asked before each question to a persona */
    int suggested, ticks;           /* there was one; the timer that asks slynxedit about it */
    SxWidget *find;                 /* while one is at it: shows that message */
    pid_t started[MAX_SESSIONS];    /* terminals opened by Invite… */
    int n_started;
    struct Base {                   /* a file as a session read it (--get): what its proposal is made from */
        char id[80], path[PATH_MAX], copy[PATH_MAX];
    } base[MOST_BASES];
    int n_base;
} CODE;

static void pen_check(void);
static void proposed_watch(void);
static int work_held(void);
static void hold(Room *r, const char *text);
static void state_show(void);
static int line_at(const Line *l, const SxWidget *view, int msg);
static Session *session_by_id(const char *id);
static void menu_free_cb(SxMenu *m, void *d);
static void persona_menu(SxWidget *w, void *d);
static void held_go(void);
static int held_back(void);
static int line_room(void);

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
        h += C.s[i].hidden && C.s[i].room == C.room[C.open].id;
    return h;
}

/* ---- rooms ---- */
static Room *room_by_id(int id)
{
    for (int i = 0; i < C.n_rooms; i++)
        if (C.room[i].id == id)
            return &C.room[i];
    return NULL;
}

static Room *room_by_name(const char *name)
{
    for (int i = 0; i < C.n_rooms; i++)
        if (!strcasecmp(C.room[i].name, name))
            return &C.room[i];
    return NULL;
}

static const char *room_label(const Room *r)
{
    return *r->name ? r->name : "Main";
}

/* ---- the phone (droid.c): what the window shows, as JSON. A room is its name, "" the first one ---- */
#define PHONE_LINES 100
#define PHONE_TEXT (64 * 1024)      /* of one line: slynxdroid ends at a MB, and all of it would come again */
#define PHONE_PICTURES 20
static struct { int nr, room; char name[96], at[8], file[420]; } SHOWN[PHONE_PICTURES];     /* the newest pictures */
static int N_SHOWN, NR;

static void phone_put(const char *what, SxJson *in)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, what, in);
    droid_send(j);
}

static SxJson *phone_item(int nr, const char *room, const char *name, const char *at)
{
    SxJson *o = sx_json_new_object();
    sx_json_set(o, "n", sx_json_new_int(nr));
    sx_json_set(o, "room", sx_json_new_string(room));
    sx_json_set(o, "name", sx_json_new_string(name));
    sx_json_set(o, "at", sx_json_new_string(at));
    return o;
}

static int by_user(const Line *l);
static void phone_faces(void);

static void phone_line(const Line *l)
{
    const Room *r = droid_on() ? room_by_id(l->room) : NULL;
    if (!r)
        return;
    char hex[8];
    SxJson *o = phone_item(l->nr, r->name, l->name, l->at);
    sx_tag_colour(C.app, l->shade, hex);
    sx_json_set(o, "color", sx_json_new_string(hex));
    size_t k = strnlen(l->text, PHONE_TEXT + 1);
    char *cut = NULL;
    if (k > PHONE_TEXT) {
        for (k = PHONE_TEXT; k && ((unsigned char) l->text[k] & 0xc0) == 0x80;)
            k--;                            /* not in the middle of a letter */
        if (asprintf(&cut, "%.*s … (cut, all of it on the PC)", (int) k, l->text) < 0)
            cut = NULL;
    }
    sx_json_set(o, "text", sx_json_new_string(cut ? cut : k <= PHONE_TEXT && !l->text[k] ? l->text : ""));
    free(cut);
    sx_json_set(o, "user", sx_json_new_bool(by_user(l)));
    if (l->is_order) {
        sx_json_set(o, "target", sx_json_new_string(l->target));
        sx_json_set(o, "private", sx_json_new_bool(l->is_private));
    }
    phone_put("line", o);
}

static void phone_picture(int i)
{
    const Room *r = droid_on() ? room_by_id(SHOWN[i].room) : NULL;
    if (!r)
        return;
    SxJson *o = phone_item(SHOWN[i].nr, r->name, SHOWN[i].name, SHOWN[i].at);
    sx_json_set(o, "file", sx_json_new_string(SHOWN[i].file));
    phone_put("picture", o);
}

static void picture_shown(int room, const char *who, const char *file)
{
    time_t now = time(NULL);
    if (N_SHOWN == PHONE_PICTURES)
        memmove(SHOWN, SHOWN + 1, sizeof *SHOWN * (size_t) --N_SHOWN);
    SHOWN[N_SHOWN].nr = ++NR;
    SHOWN[N_SHOWN].room = room;
    snprintf(SHOWN[N_SHOWN].name, sizeof SHOWN->name, "%s", who);
    snprintf(SHOWN[N_SHOWN].file, sizeof SHOWN->file, "%s", file);
    strftime(SHOWN[N_SHOWN].at, sizeof SHOWN->at, "%H:%M", localtime(&now));
    phone_picture(N_SHOWN++);
}

static void phone_rooms(void)
{
    SxJson *arr = sx_json_new_array();
    for (int i = 0; droid_on() && i < C.n_rooms; i++) {
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "room", sx_json_new_string(C.room[i].name));
        sx_json_set(o, "paused", sx_json_new_bool(C.room[i].paused));
        sx_json_push(arr, o);
    }
    phone_put("rooms", arr);
}

static int room_paused(int id)
{
    const Room *r = room_by_id(id);
    return !r || r->paused;
}

static void pause_put(Room *r, int on)
{
    int was = r->paused;
    if (r->paused != on)
        r->paused_at = time(NULL);
    r->paused = on;
    if (!on)
        r->alone = 0;
    if (was != on && droid_on())
        phone_rooms();
}

static SxJson *phone_person(const char *name, const char *pc, int room, int on, int persona)
{
    const Room *r = room_by_id(room);
    SxJson *o = sx_json_new_object();
    sx_json_set(o, "name", sx_json_new_string(name));
    sx_json_set(o, "pc", sx_json_new_string(pc));
    sx_json_set(o, "room", sx_json_new_string(r ? r->name : ""));
    sx_json_set(o, "on", sx_json_new_bool(on));
    sx_json_set(o, "persona", sx_json_new_bool(persona));
    return o;
}

/* who is there, and whom an @ can call; only when it's another list than the last one */
static void phone_people(int anyway)
{
    static char *last;
    if (!droid_on())
        return;
    SxJson *j = sx_json_new_object(), *p = sx_json_new_array(), *c = sx_json_new_array();
    for (int i = 0; i < C.ns; i++)
        if (!C.s[i].hidden)
            sx_json_push(p, phone_person(C.s[i].name, link_here(), C.s[i].room, sx_check_get(C.s[i].tick) != 0, 0));
    for (int i = 0; i < C.n_far; i++)
        sx_json_push(p, phone_person(C.far[i].name, C.far[i].pc, C.far[i].room, C.far[i].on, 0));
    for (int i = 0; i < C.n_in; i++)
        sx_json_push(p, phone_person(C.in[i].p.name, link_here(), C.in[i].room, sx_check_get(C.in[i].tick) != 0, 1));
    for (int i = 0; i < C.n_mine + C.n_far_p; i++) {
        const ChatPersona *q = i < C.n_mine ? &C.mine[i] : &C.far_p[i - C.n_mine].p;
        char call[140];
        SxJson *o = sx_json_new_object();
        snprintf(call, sizeof call, "%s@%s", q->id, i < C.n_mine ? link_here() : C.far_p[i - C.n_mine].pc);
        sx_json_set(o, "call", sx_json_new_string(call));
        sx_json_set(o, "name", sx_json_new_string(q->name));
        sx_json_push(c, o);
    }
    sx_json_set(j, "people", p);
    sx_json_set(j, "personas", c);
    char *now = sx_json_write(j, 0);
    if (!anyway && now && last && !strcmp(now, last)) {
        free(now);
        sx_json_free(j);
        return;
    }
    free(last);
    last = now;
    droid_send(j);
}

/* all there is, from the start: slynxdroid was started, or a room was cleared, closed or renamed */
static void phone_hello(void)
{
    if (!droid_on())
        return;
    phone_put("reset", sx_json_new_bool(1));
    for (int i = N_SHOWN - 1; i >= 0; i--)
        if (!room_by_id(SHOWN[i].room))
            memmove(&SHOWN[i], &SHOWN[i + 1], sizeof *SHOWN * (size_t) (--N_SHOWN - i));
    const SxTheme *t = &C.app->theme;
    const struct { const char *name; const XftColor *c; } K[] = { { "bg", &t->bg }, { "fg", &t->fg }, { "dim", &t->dim },
        { "surface", &t->surface }, { "border", &t->border }, { "accent", &t->accent }, { "accent_text", &t->accent_text } };
    SxJson *o = sx_json_new_object();
    char hex[8];
    for (size_t i = 0; i < sizeof K / sizeof *K; i++) {
        sx_color_hex(K[i].c, hex);
        sx_json_set(o, K[i].name, sx_json_new_string(hex));
    }
    sx_json_set(o, "user", sx_json_new_string(C.user));
    phone_put("theme", o);
    phone_rooms();
    phone_people(1);
    phone_faces();
    int l = C.n > PHONE_LINES ? C.n - PHONE_LINES : 0, p = 0;
    while (l < C.n || p < N_SHOWN)          /* both are in order of nr */
        if (l < C.n && C.l[l].quiet)
            l++;
        else if (p == N_SHOWN || (l < C.n && C.l[l].nr < SHOWN[p].nr))
            phone_line(&C.l[l++]);
        else
            phone_picture(p++);
}

static void room_note(int id, const char *text)
{
    Room *r = room_by_id(id);
    if (!r)
        return;
    if (droid_on()) {
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "room", sx_json_new_string(r->name));
        sx_json_set(o, "text", sx_json_new_string(text));
        phone_put("note", o);
    }
    int end = !CODE.key || chat_at_end(r->view);    /* reading further up beside slynxedit: it stays there */
    chat_add(r->view, CHAT_INFO, text);
    if (end)
        chat_to_end(r->view);
    else
        chat_stay(r->view);
}

/* something new in a room that isn't open: the mark on its tab */
static void room_news(const Room *r)
{
    int i = (int) (r - C.room);
    if (i != C.open && C.tabs)
        sx_tabs_mark(C.tabs, i, 1);
}

/* the pen, the one at work: a session's id, or a persona's behind this */
#define PERSONA_ID "persona:"

static struct InRoom *persona_at(const char *who)
{
    size_t k = strlen(PERSONA_ID);
    for (int i = 0; i < C.n_in && !strncmp(who, PERSONA_ID, k); i++)
        if (!strcmp(C.in[i].p.id, who + k))
            return &C.in[i];
    return NULL;
}

/* whose name that is, NULL: not there, or not ticked */
static const char *there(const char *who)
{
    const struct InRoom *in = persona_at(who);
    const Session *s = session_by_id(who);
    if (in)
        return sx_check_get(in->tick) ? in->p.name : NULL;
    return s && !s->hidden && sx_check_get(s->tick) ? s->name : NULL;
}

static void code_state(char *out, size_t n, int in, int all)
{
    const char *who = there(CODE.work ? CODE.worker : CODE.pen);
    if (CODE.work && who)
        snprintf(out, n, CODE.work == CHAT_A_WRITE ? _("%s writes…") : _("%s checks…"), who);
    else
        snprintf(out, n, _("%d of %d in%s%s"), in, all, who ? "  ·  ✎ " : "", who ? who : "");
}

static void state_show(void)
{
    char t[240], up[120];
    int lim = pause_limit(), in = 0, all = 0;
    const Room *r = &C.room[C.open];
    for (int i = 0; i < C.ns; i++) {
        int here = C.s[i].room == r->id && !(CODE.key && C.s[i].hidden);
        all += here;
        in += here && !C.s[i].hidden && sx_check_get(C.s[i].tick) != 0;
        sx_widget_show(C.s[i].tick, here && !C.s[i].hidden);
    }
    for (int i = 0; i < C.n_far; i++)
        sx_widget_show(C.far[i].tick, C.far[i].room == r->id);
    for (int i = 0; i < C.n_in; i++)
        sx_widget_show(C.in[i].tick, C.in[i].room == r->id);
    if (r->paused && r->alone >= lim)
        snprintf(t, sizeof t, ngettext("Paused after %d line", "Paused after %d lines", (unsigned long) r->alone), r->alone);
    else if (r->paused)
        snprintf(t, sizeof t, "%s", _("Paused"));
    else if (!all)
        snprintf(t, sizeof t, "%s", !CODE.key ? _("No sessions") : C.n_in ? "" : _("Nobody here yet"));
    else
        snprintf(t, sizeof t, ngettext("%d of %d session in", "%d of %d sessions in", (unsigned long) all), in, all);
    if (CODE.key) {                         /* the personas too */
        for (int i = 0; i < C.n_in; i++)
            all++, in += sx_check_get(C.in[i].tick) != 0;
    }
    if (CODE.key && !r->paused && all)      /* a narrow column */
        code_state(t, sizeof t, in, all);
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
    sx_button_set_text(C.pause, r->paused ? _("Resume") : _("Pause"));
    sx_button_set_kind(C.pause, r->paused ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    sx_widget_show(C.show_hid, hidden_count() > 0 && !CODE.key);
    pen_check();
    sx_window_relayout(C.win);
    phone_people(0);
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
    if (l->about)
        fprintf(f, "\n    (%s)", l->about);
    if (l->files)
        fputs("\n    path: ", f);
    for (const char *s = l->files ? l->files : ""; *s; s++)
        if (*s == '\n')
            fputs("\n    path: ", f);
        else if ((unsigned char) *s >= ' ')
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

/* @name or @name@here, not @names and not @name@otherpc */
static int calls(const char *text, const char *name)
{
    size_t k = strlen(name), h = strlen(link_here());
    for (const char *s = text; (s = strchr(s, '@')); s++) {
        if ((s > text && isalnum((unsigned char) s[-1])) || strncasecmp(s + 1, name, k))
            continue;
        const char *e = s + 1 + k;
        if (*e == '@' && isalnum((unsigned char) e[1])) {
            if (strncasecmp(e + 1, link_here(), h))
                continue;
            e += 1 + h;
        }
        if (!isalnum((unsigned char) *e) && *e != '_' && (*e != '-' || !isalnum((unsigned char) e[1])))
            return 1;
    }
    return 0;
}

static int by_user(const Line *l)
{
    size_t k = strlen(C.user);
    return !*l->sid && !strncasecmp(l->name, C.user, k) && l->name[k] == '@';
}

static void code_intro(FILE *f, const Session *s, const char *me)
{
    char run[PATH_MAX + 32];
    snprintf(run, sizeof run, "%s --code %d", C.self, CODE.key);
    const char *pen = there(CODE.pen);
    fprintf(f, "\n(This is the chat beside %s's files in slynxedit, project folder %s; you are \"%s\". Use this room's own commands, always with --code %d:\n"
               "%s --say \"text\"      answer here, only when relevant. Short; code never goes into the chat, only into a proposal\n"
               "%s --files           the files open in slynxedit, and what is selected. new:1 is one without a name yet, a FILE for the commands below too\n"
               "%s --get FILE        FILE as it stands in the editor, unsaved lines included. Read files this way, not from the disk\n"
               "%s --suggest FILE NEW     your proposal: NEW is a file outside the project with the complete new text of FILE. "
               "%s sees it in a second column and takes, edits or dismisses each change\n"
               "%s --proposal FILE   the text proposed for FILE now, by whoever has the pen: to check, compare with --get\n"
               "%s --read            the chat so far\n"
               "%s --wait %s         again in the background after every message\n"
               "Never write into the project's files yourself. Run --get again before each new proposal, %s may have changed the file, and make NEW from the text of that last --get. "
               "Propose only what was asked for. One session has the pen, only that one can propose: now %s. The others check the proposals and comment. When %s calls one of you by @name, the others stay quiet.)\n",
            C.user, CODE.dir, me, CODE.key, run, run, run, run, C.user, run, run, run, s->name, C.user,
            !strcmp(CODE.pen, s->id) ? "you" : pen ? pen : "nobody", C.user);
}

static void deliver(void)
{
    int calm = sx_setting_bool("aichat", "wake-on-call", 0);
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        if (room_paused(s->room))
            continue;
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
        int any = 0, wake = !calm;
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
            if (!for_me && (l->is_private || l->room != s->room))
                continue;
            fputc('\n', f);
            line_put(f, l);
            wake |= for_me || by_user(l) || calls(l->text, s->name);
            if (for_me) {
                fprintf(f, "\n=== DIRECT ORDER FROM %s ===\n"
                           "Target: %s\n"
                           "Only %s may act on this order.\n"
                           "===================================\n",
                        l->name, me, me);
            }
            any = 1;
        }
        const Room *in = room_by_id(s->room);
        if (!s->told && in && *in->name)
            fprintf(f, "\n(You are in the room \"%s\": you read and write only there.)\n", in->name);
        if (!s->told && CODE.key)
            code_intro(f, s, me);
        else if (!s->told)
            fprintf(f, "\n(AIchatSX is %s's shared room; you are \"%s\". Answer only when relevant: %s --say \"text\". "
                       "Files %s drops into the room come with their path: open them there. Post an image file: %s --picture FILE, or write \"picture: ...\" to paint if a picture server runs. "
                       "Full room: %s --read. Unsure: mention @%s. Direct orders from %s go to your terminal. "
                       "Installed AIcoveSX personas answer @name, @name@machine only that machine's.)\n",
                    C.user, me, C.self, C.user, C.self, C.self, C.user, C.user);
        if (!s->told && calm)
            fprintf(f, "(Agents are woken only by @name and by %s's lines; the lines in between come along then.)\n", C.user);
        fclose(f);
        if (!any)
            s->seen = C.n;
        else if (!wake)
            ;                           /* kept for the next line that calls it */
        else if (session_send(s, out))
            s->seen = C.n, s->told = 1;
        free(out);
    }
}

static void pause_tell(int room, const char *but_id)
{
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        int skip = but_id && *but_id && !strcmp(s->id, but_id);
        if (!skip && s->room == room && s->told && !s->hidden && sx_check_get(s->tick))
            session_send(s, "AIchatSX:\n\nPaused. Nothing is delivered until the user writes or resumes. "
                            "Do not send more lines.\n");
    }
}

/* ---- faces: faces/NAME.png of the settings, a persona's own picture, else what the linked machine it is on sent,
 * else the first letter. Sent as plain dots, not as a file: nothing foreign is decoded or saved here ---- */
#define MOST_FACES 64
#define SENT 64                         /* dots wide and high */
static struct Face {
    char who[96], path[PATH_MAX];       /* name@machine; "" a letter */
    ChatFace face;
    struct timespec saved;
    int size, got;                      /* got: another one was sent since it was drawn */
    uint32_t *sent;                     /* SENT x SENT from its machine; NULL none */
    int due;                            /* to be sent to the linked machines */
    unsigned long long tint;            /* the theme's colours it was drawn in, 0: its own */
} *FACE[MOST_FACES];                    /* each stays where it is: messages point to it */
static int N_FACES;

/* of several the .png: that's the one slynxsys → System → User writes */
static int face_in(const char *dir, const char *name, char *out, size_t n)
{
    DIR *d = opendir(dir);
    size_t k = strlen(name);
    int found = 0;
    char p[PATH_MAX];
    for (struct dirent *e; d && found < 2 && (e = readdir(d));) {
        const char *end = e->d_name + k;
        if (*e->d_name == '.' || strncasecmp(e->d_name, name, k) || *end != '.' || strchr(end + 1, '.') ||
            (found && strcasecmp(end, ".png")) || (size_t) snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= sizeof p || !sx_pic_is_picture(p))
            continue;
        snprintf(out, n, "%s", p);
        found = strcasecmp(end, ".png") ? 1 : 2;
    }
    if (d)
        closedir(d);
    return found != 0;
}

static int face_path(const char *name, const char *pc, char *out, size_t n)
{
    char dir[PATH_MAX - 300];
    const char *home = getenv("HOME");
    sx_config_path("slynx/faces", dir, sizeof dir);
    if (*name && !strchr(name, '/') && face_in(dir, name, out, n))
        return 1;
    const char *login = getenv("USER");         /* the user under another name (AIchatSX: Display name) */
    if (!strcmp(name, C.user) && login && *login && !strchr(login, '/') && face_in(dir, login, out, n))
        return 1;
    for (int i = 0; i < C.n_mine && !strcasecmp(pc, link_here()); i++)
        if (!strcmp(C.mine[i].name, name)) {
            snprintf(dir, sizeof dir, "%s/AIcoveSX/personas/%s", home ? home : "", C.mine[i].id);
            return face_in(dir, "picture", out, n);
        }
    return 0;
}

/* its middle square, d wide, each dot the mean of what falls onto it; round: with a soft rim, nothing outside */
static uint32_t *square(const uint32_t *px, int w, int h, int d, int round)
{
    int side = w < h ? w : h, x0 = (w - side) / 2, y0 = (h - side) / 2;
    uint32_t *out = px && side > 0 && d > 0 && d <= 4096 ? malloc((size_t) d * (size_t) d * 4) : NULL;
    for (int y = 0; out && y < d; y++)
        for (int x = 0; x < d; x++) {
            int ax = x0 + x * side / d, bx = x0 + (x + 1) * side / d, ay = y0 + y * side / d, by = y0 + (y + 1) * side / d;
            long r = 0, g = 0, b = 0, k = 0;
            bx = bx > ax ? bx : ax + 1, by = by > ay ? by : ay + 1;
            for (int j = ay; j < by; j++)
                for (int i = ax; i < bx; i++, k++) {
                    uint32_t p = px[(size_t) j * (size_t) w + (size_t) i];
                    r += p >> 16 & 0xff, g += p >> 8 & 0xff, b += p & 0xff;
                }
            double in = round ? d / 2.0 + 0.5 - hypot(x + 0.5 - d / 2.0, y + 0.5 - d / 2.0) : 1;
            uint32_t a = in <= 0 ? 0 : in >= 1 ? 255 : (uint32_t) (in * 255);
            out[(size_t) y * (size_t) d + (size_t) x] = a << 24 | (uint32_t) (r / k) << 16 | (uint32_t) (g / k) << 8 | (uint32_t) (b / k);
        }
    return out;
}

static SxImage *disc(const uint32_t *px, int w, int h, int d)
{
    uint32_t *out = square(px, w, h, d, 1);
    SxImage *im = out ? sx_image_new(C.app, out, d, d) : NULL;
    free(out);
    return im;
}

/* as 6 hex digits a dot; "" none (any more) */
static char *face_hex(const struct Face *f)
{
    int w = 0, h = 0;
    uint32_t *px = *f->path ? sx_pic_pixels(f->path, 512, &w, &h) : NULL;
    if (px)
        sx_pic_stencil(C.app, px, w, h);
    uint32_t *sq = square(px, w, h, SENT, 0);
    const uint32_t *dots = sq ? sq : f->sent;
    char *hex = calloc(1, SENT * SENT * 6 + 1);
    for (int i = 0; dots && hex && i < SENT * SENT; i++)
        snprintf(hex + i * 6, 7, "%06x", (unsigned) (dots[i] & 0xffffff));
    free(sq);
    free(px);
    return hex;
}

/* somebody's here: to the linked machines */
static void face_send(const struct Face *f)
{
    const char *at = strrchr(f->who, '@');
    if (!at || strcasecmp(at + 1, link_here()) || !link_heard())    /* who comes later gets them all: far_joined */
        return;
    char *hex = face_hex(f);
    if (hex) {
        SxJson *j = sx_json_new_object();
        sx_json_set(j, "pc", sx_json_new_string(link_here()));
        sx_json_set(j, "face_of", sx_json_new_string(f->who));
        sx_json_set(j, "face", sx_json_new_string(hex));
        link_send(j);
    }
    free(hex);
}

/* anybody's: to the phone */
static void phone_face(const struct Face *f)
{
    char *hex = droid_on() ? face_hex(f) : NULL;
    if (hex) {
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "who", sx_json_new_string(f->who));
        sx_json_set(o, "dots", sx_json_new_string(hex));
        phone_put("face", o);
    }
    free(hex);
}

static void phone_faces(void)
{
    for (int i = 0; i < N_FACES; i++)
        phone_face(FACE[i]);
}

/* one after another: all at once would be more than a link takes, and it would break */
#define FACE_MS 250
static void faces_send(SxApp *a, void *d);
static int FACES_LATER;

static void face_due(struct Face *f)
{
    f->due = 1;
    if (!FACES_LATER)
        FACES_LATER = sx_after(C.app, FACE_MS, faces_send, NULL);
}

static void faces_send(SxApp *a, void *d)
{
    (void) a, (void) d;
    FACES_LATER = 0;
    for (int i = 0, done = 0; i < N_FACES; i++) {
        if (!FACE[i]->due)
            continue;
        if (done) {
            face_due(FACE[i]);
            return;
        }
        FACE[i]->due = 0;
        face_send(FACE[i]);
        const char *at = strrchr(FACE[i]->who, '@');
        done = at && !strcasecmp(at + 1, link_here());      /* the others' cost nothing */
    }
}

/* its picture read when it's new, another file or another size; 1: it looks different now */
static int face_look(struct Face *f)
{
    char name[96], path[PATH_MAX] = "";
    struct stat st = { 0 };
    int d = chat_face_size(C.app);
    snprintf(name, sizeof name, "%s", f->who);
    char *at = strrchr(name, '@');
    if (at)
        *at++ = 0;
    if (!face_path(name, at ? at : "", path, sizeof path) || stat(path, &st) != 0)
        *path = 0;
    int again = f->tint && f->tint != sx_theme_tint(C.app);
    if (!f->got && !again && !strcmp(path, f->path) && f->size == d && st.st_mtim.tv_sec == f->saved.tv_sec && st.st_mtim.tv_nsec == f->saved.tv_nsec)
        return 0;
    SxImage *old = f->face.im;
    int w = 0, h = 0, other = strcmp(path, f->path) || st.st_mtim.tv_sec != f->saved.tv_sec || st.st_mtim.tv_nsec != f->saved.tv_nsec;
    uint32_t *px = *path ? sx_pic_pixels(path, 512, &w, &h) : NULL;
    f->tint = px && sx_pic_stencil(C.app, px, w, h) ? sx_theme_tint(C.app) : 0;
    f->face.im = px ? disc(px, w, h, d) : f->sent ? disc(f->sent, SENT, SENT, d) : NULL;
    free(px);
    f->got = 0;
    if (old)
        sx_image_free(old);
    snprintf(f->path, sizeof f->path, "%s", path);
    f->saved = st.st_mtim;
    f->size = d;
    if (other || again)
        face_due(f);
    phone_face(f);
    return 1;
}

static struct Face *face_find(const char *who)
{
    for (int i = 0; i < N_FACES; i++)
        if (!strcmp(FACE[i]->who, who))
            return FACE[i];
    struct Face *f = N_FACES < MOST_FACES && *who ? calloc(1, sizeof *f) : NULL;
    if (!f)
        return NULL;
    FACE[N_FACES++] = f;
    snprintf(f->who, sizeof f->who, "%s", who);
    size_t k = 1;
    while (((unsigned char) who[k] & 0xc0) == 0x80 && k < sizeof f->face.letter - 1)
        k++;
    snprintf(f->face.letter, sizeof f->face.letter, "%.*s", (int) k, who);
    if (k == 1)
        *f->face.letter = (char) toupper((unsigned char) *f->face.letter);
    face_look(f);
    return f;
}

static const ChatFace *face_of(const char *who)
{
    const struct Face *f = face_find(who);
    return f ? &f->face : NULL;
}

static void faces_look(void)
{
    int any = 0;
    for (int i = 0; i < N_FACES; i++)
        any |= face_look(FACE[i]);
    for (int i = 0; any && i < C.n_rooms; i++)
        sx_widget_redraw(C.room[i].view);
}

/* from a linked machine, only for somebody of its own (who: name@pc) */
static void face_got(const char *who, const char *pc, const char *hex)
{
    const char *at = strrchr(who, '@');
    size_t n = strlen(hex);
    if (!at || at == who || strcasecmp(at + 1, pc) || !strcasecmp(pc, link_here()) || strlen(who) >= sizeof FACE[0]->who ||
        (n && (n != SENT * SENT * 6 || strspn(hex, "0123456789abcdef") != n)))
        return;
    struct Face *f = face_find(who);
    uint32_t *px = f && n ? malloc(SENT * SENT * sizeof *px) : NULL;
    if (!f || (n && !px))
        return;
    for (int i = 0; px && i < SENT * SENT; i++) {
        char one[7];
        memcpy(one, hex + i * 6, 6);
        one[6] = 0;
        px[i] = 0xff000000u | (uint32_t) strtoul(one, NULL, 16);
    }
    free(f->sent);
    f->sent = px;
    f->got = 1;
    faces_look();
}

static int line_room(void)
{
    if (C.n == C.cap) {
        Line *l = realloc(C.l, sizeof *l * (size_t) (C.cap ? C.cap * 2 : 64));
        if (!l)
            return 0;
        C.l = l;
        C.cap = C.cap ? C.cap * 2 : 64;
    }
    return 1;
}

static void line_add(Room *r, int pid, const char *sid, const char *name, const char *pc, int shade,
                     const char *target, int is_order, int is_private, const char *text)
{
    if (!line_room())
        return;
    Line *l = &C.l[C.n];
    memset(l, 0, sizeof *l);
    time_t now = time(NULL);
    l->room = r->id;
    r->said_at = now;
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
        snprintf(head, sizeof head, "%s → %s%s  %s", l->name, l->target, is_private ? _(" (private)") : "", l->at);
    else
        snprintf(head, sizeof head, "%s  %s", l->name, l->at);
    l->shade = shade;
    l->nr = ++NR;
    phone_line(l);
    int end = !CODE.key || chat_at_end(r->view);
    l->msg = chat_add_from(r->view, head, shade, text);
    if (!end)
        chat_stay(r->view);
    chat_set_face(r->view, l->msg, face_of(l->name));
    room_news(r);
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

/* the one that looks least like those in use and the user's; all in use: any */
static int free_shade(void)
{
    char hex[SHADES][8];
    int used[SHADES] = { 1 }, best = 0;
    double far = -1;
    for (int s = 0; s < SHADES; s++)
        sx_tag_colour(C.app, s, hex[s]);
    for (int i = 0; i < SHADES - 1; i++)
        if (*FAR[i].name)
            used[FAR[i].shade] = 1;
    for (int i = 0; i < C.ns; i++)
        used[C.s[i].shade] = 1;
    for (int s = 1; s < SHADES; s++) {
        double near = 10;
        for (int o = 0; o < SHADES; o++) {
            double d = used[o] ? sx_color_distance(hex[s], hex[o]) : 10;
            near = d < near ? d : near;
        }
        if (!used[s] && near > far)
            far = near, best = s;
    }
    if (best)
        return best;
    unsigned r = 0;
    if (getrandom(&r, sizeof r, 0) != (ssize_t) sizeof r)
        r = (unsigned) getpid();
    return 1 + (int) (r % (SHADES - 1));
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

static void room_into(SxJson *j, const Room *r)
{
    char t[24];
    if (!*r->name)
        return;
    snprintf(t, sizeof t, "%lld", r->made);
    sx_json_set(j, "room", sx_json_new_string(r->name));
    sx_json_set(j, "room_made", sx_json_new_string(t));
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
        const Room *r = room_by_id(C.s[i].room);
        if (r)
            room_into(one, r);
        sx_json_push(arr, one);
    }
    sx_json_set(j, "sessions", arr);
    arr = sx_json_new_array();
    for (int i = 0; i < C.n_mine; i++) {
        SxJson *one = sx_json_new_object();
        sx_json_set(one, "id", sx_json_new_string(C.mine[i].id));
        sx_json_set(one, "name", sx_json_new_string(C.mine[i].name));
        sx_json_push(arr, one);
    }
    sx_json_set(j, "personas", arr);
    link_send(j);
}

static void drop_session(int idx)
{
    hub_wait_stop(C.app, &C.s[idx].wait_fd);
    sx_widget_destroy(C.s[idx].tick);
    memmove(&C.s[idx], &C.s[idx + 1], sizeof C.s[0] * (size_t) (--C.ns - idx));
}

static void order_open(const char *target, int local);

static void code_call(char *out, size_t n)
{
    snprintf(out, n, "Join the chat beside the files in slynxedit: run %s --code %d --wait NAME in the background "
                     "(with your session name), and again after every message.", C.self, CODE.key);
}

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
        char m[400];
        snprintf(m, sizeof m, "%s: %s", s->name, _("No agent is running in this terminal."));
        room_note(s->room, m);
        return;
    }
    char call[PATH_MAX + 400];
    if (CODE.key)
        code_call(call, sizeof call);
    else if (!s->auto_term)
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

/* ---- rooms: made, renamed, closed, a session put into one ---- */
static int OWN_SAVES;                   /* our own saves, not yet heard of again (on_settings) */
static void own_save(void)
{
    OWN_SAVES += sx_settings_save(C.app, "aichat") != 0;
}

static void head_clicked(SxWidget *w, int i, void *d);
static void msg_context(SxWidget *w, int i, SxMenu *m, void *d);
static void picture_save(SxWidget *w, const char *file, void *d);
static void tabs_fill(void);
static void name_clean(const char *in, char *out, size_t n);

/* a room's name: as a session's, without "|" (between the names in the settings); 0: none is left, or it's
 * the first one's */
static int room_name(const char *in, char *out, size_t n)
{
    name_clean(in, out, n);
    for (char *p = out; *p; p++)
        if (*p == '|')
            *p = ' ';
    sx_trim(out);
    size_t k = strlen(out), at = k;     /* cut in the middle of a letter: that letter away */
    while (at && ((unsigned char) out[at - 1] & 0xc0) == 0x80)
        at--;
    if (at && (unsigned char) out[at - 1] >= 0xc0) {
        unsigned char c = (unsigned char) out[at - 1];
        if (k - at + 1 < (size_t) (c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2))
            out[at - 1] = 0;
    }
    return *out != 0;
}

/* closed and renamed rooms: a machine that missed it still has the old one, and must not bring it back */
#define MAX_GONE 24
static struct Gone {
    char name[ROOM_NAME], to[ROOM_NAME];    /* to: its new name, "" closed */
    long long at;
} GONE[MAX_GONE];
static int N_GONE;

static struct Gone *gone_find(const char *name)
{
    for (int i = 0; i < N_GONE; i++)
        if (!strcasecmp(GONE[i].name, name))
            return &GONE[i];
    return NULL;
}

static void gone_drop(const char *name)
{
    struct Gone *g = gone_find(name);
    if (g)
        memmove(g, g + 1, sizeof *g * (size_t) (--N_GONE - (g - GONE)));
}

static void gone_add(const char *name, const char *to, long long at)
{
    char was[ROOM_NAME];
    snprintf(was, sizeof was, "%s", name);  /* (name may lie in GONE) */
    gone_drop(was);
    if (N_GONE == MAX_GONE)
        memmove(GONE, GONE + 1, sizeof *GONE * (size_t) --N_GONE);
    struct Gone *g = &GONE[N_GONE++];
    snprintf(g->name, sizeof g->name, "%s", was);
    snprintf(g->to, sizeof g->to, "%s", to);
    g->at = at;
}

/* now, but after that name went, also when the clocks differ */
static long long now_after(const char *name)
{
    const struct Gone *g = gone_find(name);
    long long now = time(NULL);
    return g && g->at >= now ? g->at + 1 : now;
}

/* the views of closed rooms, empty, for the next ones: a message's menu may be open and still hold one */
static SxWidget *SPARE[MAX_ROOMS];
static int N_SPARE;

static Room *room_add(const char *name, long long made)
{
    if (C.n_rooms == MAX_ROOMS)
        return NULL;
    Room *r = &C.room[C.n_rooms++];
    memset(r, 0, sizeof *r);
    r->id = ++C.last_room;
    snprintf(r->name, sizeof r->name, "%s", name);
    r->made = made;
    gone_drop(name);
    r->view = N_SPARE ? SPARE[--N_SPARE] : chat_new(C.win, _("No messages"));
    chat_on_head(r->view, head_clicked, NULL);
    chat_on_context(r->view, msg_context, NULL);
    chat_on_picture(r->view, picture_save, NULL);
    chat_picture_icon(r->view, "document-save");
    sx_widget_show(r->view, C.n_rooms - 1 == C.open);
    return r;
}

static void rooms_save(void)
{
    char all[MAX_ROOMS * (ROOM_NAME + 24)] = "", gone[MAX_GONE * (2 * ROOM_NAME + 24)] = "";
    size_t k = 0;
    for (int i = 1; i < C.n_rooms; i++)
        k += (size_t) snprintf(all + k, sizeof all - k, "%s%s|%lld", i > 1 ? "|" : "", C.room[i].name, C.room[i].made);
    k = 0;
    for (int i = 0; i < N_GONE; i++)
        k += (size_t) snprintf(gone + k, sizeof gone - k, "%s%s|%s|%lld", i ? "|" : "", GONE[i].name, GONE[i].to, GONE[i].at);
    if (*gone)
        sx_setting_put("aichat", "rooms-gone", gone);
    else
        sx_setting_remove("aichat", "rooms-gone");
    if (*all)
        sx_setting_put("aichat", "rooms", all);
    else
        sx_setting_remove("aichat", "rooms");
    own_save();
}

static void rooms_load(void)
{
    const char *v = sx_setting_get("aichat", "rooms");
    char *all = strdup(v ? v : ""), *rest = all, name[ROOM_NAME];
    for (char *one, *made; all && (one = strsep(&rest, "|")) && (made = strsep(&rest, "|"));)
        if (room_name(one, name, sizeof name) && !room_by_name(name))
            room_add(name, atoll(made));
    free(all);
    v = sx_setting_get("aichat", "rooms-gone");
    rest = all = strdup(v ? v : "");
    for (char *one, *to, *at; all && (one = strsep(&rest, "|")) && (to = strsep(&rest, "|")) && (at = strsep(&rest, "|"));)
        if (room_name(one, name, sizeof name) && !room_by_name(name)) {
            char new[ROOM_NAME];
            room_name(to, new, sizeof new);
            gone_add(name, new, atoll(at));
        }
    free(all);
}

static void room_tell(const char *what, const char *name, const char *to, long long at)
{
    char t[24];
    snprintf(t, sizeof t, "%lld", at);
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    sx_json_set(j, what, sx_json_new_string(name));
    sx_json_set(j, "at", sx_json_new_string(t));
    if (to)
        sx_json_set(j, "to", sx_json_new_string(to));
    link_send(j);
}

/* another machine's room: ours of that name, made when there's none; NULL: no name, or too many */
static Room *room_far(const SxJson *j)
{
    const char *raw = sx_json_str(sx_json_get(j, "room")), *m = sx_json_str(sx_json_get(j, "room_made"));
    long long made = m ? atoll(m) : 0;
    char name[ROOM_NAME];
    if (!raw || !*raw)
        return &C.room[0];
    if (!room_name(raw, name, sizeof name))
        return NULL;
    Room *r;
    for (int hop = 0; !(r = room_by_name(name)) && hop < 8; hop++) {
        const struct Gone *g = gone_find(name);
        if (!g || made > g->at)
            break;                      /* never heard of it, or made again since */
        room_tell(*g->to ? "room_rename" : "room_close", g->name, *g->to ? g->to : NULL, g->at);
        if (!*g->to)
            return NULL;
        made = g->at;
        snprintf(name, sizeof name, "%s", g->to);
    }
    if (!r && (r = room_add(name, made))) {
        tabs_fill();
        rooms_save();
    } else if (r && made > r->made) {
        r->made = made;
        rooms_save();
    }
    return r;
}

/* which room a session was put into, by its name: "Ann|work|Bob|games". out "": the first one, or unknown */
static void put_get(const char *who, char *out, size_t n)
{
    const char *v = sx_setting_get("aichat", "session-rooms");
    char *all = strdup(v ? v : ""), *rest = all, *name, *room;
    *out = 0;
    while (all && (name = strsep(&rest, "|")) && (room = strsep(&rest, "|")))
        if (!strcmp(name, who))
            snprintf(out, n, "%s", room);
    free(all);
}

/* who NULL: only the names of rooms that are gone or renamed (from → to, to "" gone) */
static void put_set(const char *who, const char *to, const char *from)
{
    const char *v = sx_setting_get("aichat", "session-rooms");
    char *all = strdup(v ? v : ""), *rest = all, *name, *room, *out = NULL;
    size_t n = 0;
    FILE *f = all ? open_memstream(&out, &n) : NULL;
    if (!f) {
        free(all);
        return;
    }
    int k = 0;
    if (who && *to && !strchr(who, '|'))
        k = fprintf(f, "%s|%s", who, to) > 0;
    while ((name = strsep(&rest, "|")) && (room = strsep(&rest, "|"))) {
        if (who ? !strcmp(name, who) : !strcasecmp(room, from) && !*to)
            continue;
        if (k++ >= 40)                  /* the ones put somewhere last */
            break;
        fprintf(f, "%s%s|%s", k > 1 ? "|" : "", name, !who && !strcasecmp(room, from) ? to : room);
    }
    fclose(f);
    if (out && *out)
        sx_setting_put("aichat", "session-rooms", out);
    else
        sx_setting_remove("aichat", "session-rooms");
    free(out);
    free(all);
}

static void room_show(int i)
{
    C.open = i;
    for (int k = 0; k < C.n_rooms; k++)
        sx_widget_show(C.room[k].view, k == i);
    sx_tabs_set(C.tabs, i);
    sx_tabs_mark(C.tabs, i, 0);
    state_show();
    sx_window_focus(C.win, C.input);
}

/* a session of this machine into a room: from now on it reads that one, and nothing of what waited for it */
static void session_put(Session *s, Room *r, int keep)
{
    if (s->room == r->id)
        return;
    s->room = r->id;
    s->seen = s->order_seen = C.n;
    s->told = 0;
    if (keep && !s->auto_term) {
        put_set(s->name, r->name, NULL);
        own_save();
    }
    state_show();
    roster_send();
}

static int ASK_ROOM;                    /* the room a question is about; 0: a new one */

/* a room's picture files: gone with its messages (before chat_clear, the view has their names) */
static void pictures_drop(SxWidget *view)
{
    for (int i = 0; i < chat_count(view); i++)
        if (chat_who(view, i) == CHAT_PICTURE)
            unlink(chat_text(view, i));
}

static void lines_drop(int room)
{
    int to = 0;
    for (int i = 0; i < C.n; i++) {
        if (C.l[i].room != room) {
            C.l[to++] = C.l[i];
            continue;
        }
        free(C.l[i].text);
        free(C.l[i].files);
        free(C.l[i].about);
        for (int k = 0; k < C.ns; k++) {        /* i counts from the old start: to + what's dropped so far */
            C.s[k].drop += i < C.s[k].seen;
            C.s[k].order_drop += i < C.s[k].order_seen;
        }
    }
    C.n = to;
    for (int k = 0; k < C.ns; k++) {
        C.s[k].seen -= C.s[k].drop;
        C.s[k].order_seen -= C.s[k].order_drop;
        C.s[k].drop = C.s[k].order_drop = 0;
    }
}

/* its sessions go to the first room, unticked: nobody hears a room the user didn't put them into.
 * into: the room it became, when that is there already; they stay ticked */
static void room_close(int i, long long at, Room *into)
{
    if (i < 1 || i >= C.n_rooms)
        return;
    int id = C.room[i].id;
    char name[ROOM_NAME], new[ROOM_NAME];
    snprintf(name, sizeof name, "%s", C.room[i].name);
    snprintf(new, sizeof new, "%s", into ? into->name : "");
    int to = into ? into->id : C.room[0].id;
    if (HELD.text && HELD.room == id) {     /* the user's waiting line: along, or back to the user */
        if (into)
            HELD.room = to;
        else
            held_back();
    }
    lines_drop(id);
    for (int k = 0; k < C.ns; k++)
        if (C.s[k].room == id) {
            C.s[k].room = to;
            C.s[k].seen = C.s[k].order_seen = C.n;
            C.s[k].told = 0;
            if (!into)
                sx_check_set(C.s[k].tick, 0);
        }
    for (int k = 0; k < C.n_far; k++)
        if (C.far[k].room == id)
            C.far[k].room = to;
    for (int k = C.n_in - 1; k >= 0; k--)
        if (C.in[k].room == id) {
            sx_widget_destroy(C.in[k].tick);
            memmove(&C.in[k], &C.in[k + 1], sizeof C.in[0] * (size_t) (--C.n_in - k));
        }
    for (int k = C.n_called - 1; k >= 0; k--)
        if (C.called[k].room == id)
            memmove(&C.called[k], &C.called[k + 1], sizeof C.called[0] * (size_t) (--C.n_called - k));
    pictures_drop(C.room[i].view);
    chat_clear(C.room[i].view);
    sx_widget_show(C.room[i].view, 0);
    SPARE[N_SPARE++] = C.room[i].view;
    memmove(&C.room[i], &C.room[i + 1], sizeof C.room[0] * (size_t) (--C.n_rooms - i));
    if (C.open >= i)
        C.open--;
    gone_add(name, new, at);
    put_set(NULL, new, name);
    rooms_save();
    tabs_fill();
    room_show(C.open);
    roster_send();
    phone_hello();
}

/* its messages gone. A new id: what is still on its way to the old one, an answer or a picture, finds no room */
static void room_clear(Room *r)
{
    int old = r->id, id = ++C.last_room;
    pictures_drop(r->view);
    chat_clear(r->view);
    lines_drop(old);
    for (int k = 0; k < C.ns; k++)
        if (C.s[k].room == old)
            C.s[k].room = id;
    for (int k = 0; k < C.n_far; k++)
        if (C.far[k].room == old)
            C.far[k].room = id;
    for (int k = 0; k < C.n_in; k++)
        if (C.in[k].room == old)
            C.in[k].room = id;
    for (int k = C.n_called - 1; k >= 0; k--)
        if (C.called[k].room == old)
            memmove(&C.called[k], &C.called[k + 1], sizeof C.called[0] * (size_t) (--C.n_called - k));
    if (ASK_ROOM == old)
        ASK_ROOM = id;
    if (HELD.room == old)
        HELD.room = id;
    r->id = id;
    r->alone = 0;
    r->cleared_at = time(NULL);
    phone_hello();
}

static void room_rename(Room *r, const char *name, long long at)
{
    put_set(NULL, name, r->name);
    gone_add(r->name, name, at);
    gone_drop(name);
    r->made = at;
    snprintf(r->name, sizeof r->name, "%s", name);
    rooms_save();
    tabs_fill();
    state_show();
    phone_hello();
}

static char ASK_WHO[96];                /* … for this session (name@host), "" none */
static int ASK_LOCAL;
static void put_there(const char *who, int local, Room *r);

/* the room of that (clean) name, made when there's none; NULL: too many */
static Room *room_get(const char *name)
{
    Room *r = room_by_name(name);
    if (!r && (r = room_add(name, now_after(name)))) {
        tabs_fill();
        rooms_save();
    }
    return r;
}

static void room_named(int button, const char *text, void *d)
{
    (void) d;
    char name[ROOM_NAME], old[ROOM_NAME];
    if (button != 1 || !room_name(text, name, sizeof name) || !strcasecmp(name, "Main"))
        return;
    Room *r = room_by_name(name), *was = ASK_ROOM ? room_by_id(ASK_ROOM) : NULL;
    if (ASK_ROOM) {
        if (!was || (r && r != was) || !strcmp(was->name, name))
            return;
        snprintf(old, sizeof old, "%s", was->name);
        long long at = now_after(name);
        room_rename(was, name, at);
        room_tell("room_rename", old, name, at);
        return;
    }
    if (!(r = room_get(name)))
        return;
    if (*ASK_WHO)
        put_there(ASK_WHO, ASK_LOCAL, r);
    else
        room_show((int) (r - C.room));
}

static void room_ask(int id, const char *who, int local)
{
    const char *buttons[] = { _("Cancel"), id ? _("Rename") : _("Create") };
    const Room *r = id ? room_by_id(id) : NULL;
    ASK_ROOM = id;
    ASK_LOCAL = local;
    snprintf(ASK_WHO, sizeof ASK_WHO, "%s", who);
    sx_ask_text(C.app, C.win, id ? _("Rename room") : _("New room"), _("Name:"), r ? r->name : "", -1, buttons, 2,
                room_named, NULL);
}

static void machines_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *const argv[] = { "slynxsys", "--page", "ai/machines", NULL };
    sx_spawn(argv, NULL);
}

static void more_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    room_ask(0, "", 1);
}

static void close_answer(int button, void *d)
{
    (void) d;
    Room *r = room_by_id(ASK_ROOM);
    if (button != 1 || !r || r == C.room)
        return;
    char name[ROOM_NAME];
    snprintf(name, sizeof name, "%s", r->name);
    long long at = time(NULL);
    if (at < r->made)
        at = r->made;                   /* made by a clock ahead of ours */
    room_close((int) (r - C.room), at, NULL);
    room_tell("room_close", name, NULL, at);
}

static void tab_close(SxWidget *w, int i, void *d)
{
    (void) w, (void) d;
    if (i < 1 || i >= C.n_rooms)
        return;
    const char *buttons[] = { _("Cancel"), _("Close room") };
    char q[500];
    ASK_ROOM = C.room[i].id;
    snprintf(q, sizeof q, _("Close %s on all linked machines? Its messages are deleted."), C.room[i].name);
    sx_ask(C.app, C.win, _("Close room"), q, buttons, 2, close_answer, NULL);
}

static void menu_free_cb(SxMenu *m, void *d);

static void tab_rename_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    room_ask((int) (intptr_t) d, "", 1);
}

static void tab_close_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    Room *r = room_by_id((int) (intptr_t) d);
    if (r)
        tab_close(NULL, (int) (r - C.room), NULL);
}

static void tab_menu(SxWidget *w, int i, void *d)
{
    (void) w, (void) d;
    if (i < 1 || i >= C.n_rooms)
        return;
    void *id = (void *) (intptr_t) C.room[i].id;
    SxMenu *m = sx_menu_new(C.app);
    sx_menu_add(m, _("Rename…"), tab_rename_cb, id);
    sx_menu_add(m, _("Close room"), tab_close_cb, id);
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void tab_chosen(SxWidget *w, void *d)
{
    (void) d;
    room_show(sx_tabs_get(w));
}

static void tabs_fill(void)
{
    const char *names[MAX_ROOMS];
    int marks[MAX_ROOMS] = { 0 };
    static int had[MAX_ROOMS], n_had;
    for (int i = 0; i < C.n_rooms; i++) {
        names[i] = room_label(&C.room[i]);
        for (int k = 0; C.tabs && k < n_had; k++)
            if (had[k] == C.room[i].id)
                marks[i] = sx_tabs_marked(C.tabs, k);
    }
    if (C.tabs)
        sx_widget_destroy(C.tabs);
    C.tabs = sx_tabs_new(C.win, names, C.n_rooms, C.open);
    for (int i = 0; i < C.n_rooms; i++)
        sx_tabs_name(C.tabs, i, names[i]);      /* a room called Files stays Files */
    sx_widget_on_change(C.tabs, tab_chosen, NULL);
    sx_tabs_closable(C.tabs, tab_close, NULL);
    sx_tabs_keep(C.tabs, 0);
    sx_tabs_on_menu(C.tabs, tab_menu, NULL);
    for (int i = 0; i < C.n_rooms; i++) {
        sx_tabs_mark(C.tabs, i, marks[i] && i != C.open);
        had[i] = C.room[i].id;
    }
    n_had = C.n_rooms;
    sx_widget_show(C.tabs, !CODE.key);
    sx_window_relayout(C.win);
    phone_rooms();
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

static FarSession *far_by_full(const char *who)
{
    char fn[140];
    for (int i = 0; i < C.n_far; i++) {
        snprintf(fn, sizeof fn, "%.50s@%.40s", C.far[i].name, C.far[i].pc);
        if (!strcasecmp(fn, who))
            return &C.far[i];
    }
    return NULL;
}

/* a session into a room; one of another machine: that machine does it, and its list says so */
static void put_there(const char *who, int local, Room *r)
{
    if (local) {
        Session *s = session_by_full(who);
        if (s)
            session_put(s, r, 1);
        return;
    }
    const FarSession *f = far_by_full(who);
    if (!f)
        return;
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    sx_json_set(j, "target_pc", sx_json_new_string(f->pc));
    sx_json_set(j, "room_session", sx_json_new_string(f->name));
    room_into(j, r);
    link_send(j);
}

static void menu_room_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    Room *r = room_by_id((int) (intptr_t) d);
    if (r)
        put_there(MENU_TARGET, MENU_LOCAL, r);
}

static void menu_new_room_cb(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    room_ask(0, MENU_TARGET, MENU_LOCAL);
}

static void room_menu(SxMenu *m, int now)
{
    SxMenu *sub = sx_menu_new(C.app);
    for (int i = 0; i < C.n_rooms; i++)
        sx_menu_add_check(sub, room_label(&C.room[i]), C.room[i].id == now, menu_room_cb,
                          (void *) (intptr_t) C.room[i].id);
    sx_menu_add_separator(sub);
    sx_menu_add(sub, _("New room…"), menu_new_room_cb, NULL);
    sx_menu_add_sub(m, _("Room"), sub);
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
    char label[240];
    snprintf(label, sizeof label, _("Order %s…"), MENU_TARGET);
    sx_menu_add(m, label, menu_order_cb, NULL);
    if (!sx_check_get(f->tick))
        sx_menu_disable(m, 0);
    room_menu(m, f->room);
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void far_personas_drop(const char *peer)
{
    int to = 0;
    for (int i = 0; i < C.n_far_p; i++)
        if (strcmp(C.far_p[i].peer, peer))
            C.far_p[to++] = C.far_p[i];
    C.n_far_p = to;
}

/* arr NULL: a version that doesn't tell */
static void far_personas(const char *peer, const char *pc, const SxJson *arr)
{
    far_personas_drop(peer);
    for (size_t k = 0; k < sx_json_len(arr) && C.n_far_p < MAX_FAR_PERSONAS; k++) {
        const SxJson *one = sx_json_at(arr, k);
        const char *id = sx_json_str_or(sx_json_get(one, "id"), "");
        FarPersona *f = &C.far_p[C.n_far_p];
        if (strlen(id) >= sizeof f->p.id || !persona_call_ok(id))
            continue;
        memset(f, 0, sizeof *f);
        snprintf(f->peer, sizeof f->peer, "%.63s", peer);
        snprintf(f->pc, sizeof f->pc, "%.63s", pc);
        snprintf(f->p.id, sizeof f->p.id, "%s", id);
        name_clean(sx_json_str_or(sx_json_get(one, "name"), id), f->p.name, sizeof f->p.name);
        if (!*f->p.name)
            snprintf(f->p.name, sizeof f->p.name, "%s", id);
        C.n_far_p++;
    }
}

static void far_drop_peer(const char *peer)
{
    int changed = 0;
    far_personas_drop(peer);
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
    int ons[MAX_FAR], rooms[MAX_FAR], n = 0;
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
        const Room *r = room_far(one);
        if (!r)
            continue;
        rooms[n] = r->id;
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
            changed |= C.far[i].room != rooms[keep] || C.far[i].on != ons[keep];
            C.far[i].on = ons[keep];
            C.far[i].room = rooms[keep];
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
        f->room = rooms[k];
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
        state_show();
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
    char label[240];
    snprintf(label, sizeof label, _("Order %s…"), MENU_TARGET);
    sx_menu_add(m, label, menu_order_cb, NULL);
    if (!sx_check_get(s->tick))
        sx_menu_disable(m, 0);
    room_menu(m, s->room);
    sx_menu_add(m, _("Hide"), menu_hide_cb, NULL);
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void show_hidden_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].hidden && C.s[i].room == C.room[C.open].id) {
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

/* opened by Invite…: in at once, it got the call as its first words */
static void code_started(Session *s)
{
    for (int k = 0; k < CODE.n_started; k++)
        if (s->term_pid > 0 && CODE.started[k] == s->term_pid) {
            s->hidden = 0;
            s->called_at = sx_now_ms();
            sx_check_set(s->tick, 1);
            sx_widget_show(s->tick, 1);
        }
}

/* a session that joins, not ticked yet: into the room the user last put one of its name into */
static void session_back(Session *s)
{
    if (CODE.key)
        return;
    char name[ROOM_NAME];
    put_get(s->name, name, sizeof name);
    Room *r = *name ? room_by_name(name) : NULL;
    if (r)
        session_put(s, r, 0);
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
        *s = (Session) { .room = C.room[0].id, .pid = pid, .term_pid = tp, .wait_fd = -1,
                         .shade = shade, .seen = C.n, .order_seen = C.n };
        snprintf(s->id, sizeof s->id, "%s", id);
        name_for(s, want_name && *want_name ? want_name : "Agent", s->name, sizeof s->name);
        s->tick = sx_check_new(C.win, s->name, 0);
        sx_widget_on_change(s->tick, ticked, NULL);
        sx_check_on_menu(s->tick, tick_menu, NULL);
        C.ns++;
        code_started(s);
        session_back(s);
        state_show();
        roster_send();
    } else {
        s->pid = pid;
        if (tp > 0)
            s->term_pid = tp;
        if (CODE.key && s->hidden && s->auto_term)
            s->hidden = 0;              /* came by itself: shown, not ticked */
        if (want_name && *want_name) {
            int first = s->auto_term;
            s->auto_term = 0;
            char name[64];
            name_for(s, want_name, name, sizeof name);
            if (strcmp(s->name, name)) {
                snprintf(s->name, sizeof s->name, "%s", name);
                sx_check_set_text(s->tick, name);
                state_show();
                roster_send();
            }
            if (first && !sx_check_get(s->tick))
                session_back(s);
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
            *s = (Session) { .room = C.room[0].id, .pid = tp, .term_pid = tp, .wait_fd = -1, .shade = shade,
                             .seen = C.n, .order_seen = C.n, .auto_term = 1, .hidden = CODE.key != 0 };
            snprintf(s->id, sizeof s->id, "term-%d", tp);
            name_for(s, want, s->name, sizeof s->name);
            s->tick = sx_check_new(C.win, s->name, 0);
            sx_widget_on_change(s->tick, ticked, NULL);
            sx_check_on_menu(s->tick, tick_menu, NULL);
            sx_widget_show(s->tick, !s->hidden);
            C.ns++;
            changed = 1;
            code_started(s);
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

/* a persona came, went or got another name: the other machines hear of it */
static void personas_look(void)
{
    static ChatPersona now[MOST_PERSONAS];
    memset(now, 0, sizeof now);
    int n = personas_list(C.user, now, MOST_PERSONAS);
    if (n == C.n_mine && !memcmp(now, C.mine, sizeof now))
        return;
    memcpy(C.mine, now, sizeof now);
    C.n_mine = n;
    roster_send();
}

static void look(SxApp *a, void *d)
{
    for (int i = CODE.n_started - 1; i >= 0; i--)
        if (waitpid(CODE.started[i], NULL, WNOHANG) != 0)
            CODE.started[i] = CODE.started[--CODE.n_started];
    proposed_watch();
    discover_terms();
    prune_waited();
    personas_look();
    faces_look();
    sx_after(a, LOOK_MS, look, d);
}

/* ---- cross-machine sync ---- */
static void far_send(const Room *r, const char *name, const char *text, const char *target, int is_order, int is_private)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    room_into(j, r);
    if (name) {
        sx_json_set(j, "name", sx_json_new_string(name));
        sx_json_set(j, *r->name ? "said" : "text", sx_json_new_string(text));
        if (is_order && target && *target) {
            sx_json_set(j, "order", sx_json_new_bool(1));
            sx_json_set(j, "target", sx_json_new_string(target));
            if (is_private)
                sx_json_set(j, "private", sx_json_new_bool(1));
        }
    } else {
        sx_json_set(j, *r->name ? "room_paused" : "paused", sx_json_new_bool(r->paused));
    }
    link_send(j);
}

/* a machine that comes (back) hears which rooms were paused and cleared meanwhile; the newer pause or resume counts.
 * Told as seconds ago: the clocks of two machines differ */
static int ago(long long at)
{
    long long s = time(NULL) - at;
    return s < 0 ? 0 : s > 1000000000 ? 1000000000 : (int) s;
}

static void far_joined(void)
{
    roster_send();
    for (int i = 0; i < N_FACES; i++)
        face_due(FACE[i]);
    for (int i = 0; i < C.n_rooms; i++) {
        const Room *r = &C.room[i];
        if (!r->paused_at && !r->cleared_at)
            continue;
        SxJson *j = sx_json_new_object();
        sx_json_set(j, "pc", sx_json_new_string(link_here()));
        room_into(j, r);
        if (r->paused_at) {
            sx_json_set(j, "pause_state", sx_json_new_bool(r->paused));
            sx_json_set(j, "pause_ago", sx_json_new_int(ago(r->paused_at)));
        }
        if (r->cleared_at)
            sx_json_set(j, "cleared_ago", sx_json_new_int(ago(r->cleared_at)));
        link_send(j);
    }
}

static void after_line(Room *r, const char *sid, const char *who, const char *text);

/* ---- pictures: each one once, two a minute from one agent ---- */
#define PICTURES_A_MINUTE 2

/* who: name@host; the user's own don't count. 1 yes, 0 no, -1 no, and it was said already */
static int picture_may(const char *who)
{
    static struct {
        char who[96];
        long long at[PICTURES_A_MINUTE];    /* 0: free */
        int said;
    } by[32];
    long long now = sx_now_ms();
    int mine = -1, old = 0;
    for (int i = 0; i < 32; i++) {
        long long last = 0, least = 0;
        for (int k = 0; k < PICTURES_A_MINUTE; k++) {
            if (by[i].at[k] && now - by[i].at[k] >= 60000)
                by[i].at[k] = 0;
            last = by[i].at[k] > last ? by[i].at[k] : last;
            least = by[old].at[k] > least ? by[old].at[k] : least;
        }
        if (!strcasecmp(by[i].who, who))
            mine = i;
        if (last < least)
            old = i;
    }
    if (mine < 0) {
        mine = old;
        memset(&by[mine], 0, sizeof by[mine]);
        snprintf(by[mine].who, sizeof by[mine].who, "%s", who);
    }
    for (int k = 0; k < PICTURES_A_MINUTE; k++)
        if (!by[mine].at[k]) {
            by[mine].at[k] = now;
            by[mine].said = 0;
            return 1;
        }
    return by[mine].said++ ? -1 : 0;
}

static int picture_may_in(int room, const char *name, const char *pc)
{
    char who[96], m[400];
    snprintf(who, sizeof who, "%.50s@%.40s", name, pc);
    int may = strcasecmp(name, C.user) ? picture_may(who) : 1;
    if (!may) {
        snprintf(m, sizeof m, _("%s: no more than %d pictures a minute."), who, PICTURES_A_MINUTE);
        room_note(room, m);
    }
    return may > 0;
}

/* a picture's file name is its own on all machines: 1 the first time. 0.5.6 announces what it fetched as if it
 * were new, and two of them pass one picture back and forth without end */
static int picture_new(const char *rel)
{
    static char seen[256][64];
    static unsigned at;
    const char *name = strrchr(rel, '/');
    name = name ? name + 1 : rel;
    for (int i = 0; i < 256; i++)
        if (!strncmp(seen[i], name, sizeof seen[0] - 1))
            return 0;
    snprintf(seen[at++ % 256], sizeof seen[0], "%s", name);
    return 1;
}

static void note_send(const Room *r, const char *who, const char *why)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    sx_json_set(j, "name", sx_json_new_string(who));
    sx_json_set(j, "persona_note", sx_json_new_string(why));
    room_into(j, r);
    link_send(j);
}

/* pictures the user dropped on a linked machine, on their way here: their names there, and whose they are (name@pc) */
static struct { char rel[160], from[96]; } COMING[16];
static int N_COMING;

static void picture_coming(const char *rel, const char *pc)
{
    int i = N_COMING++ % (int) (sizeof COMING / sizeof *COMING);
    snprintf(COMING[i].rel, sizeof COMING[i].rel, "%s", rel);
    snprintf(COMING[i].from, sizeof COMING[i].from, "%.50s@%.40s", C.user, pc);
}

/* one of them is here now: our sessions get its path, always our own copy's */
static void picture_tell(Room *r, const char *file)
{
    int at = -1;
    size_t n = strlen(file);
    for (int i = 0; i < (int) (sizeof COMING / sizeof *COMING); i++) {
        size_t k = strlen(COMING[i].rel);
        if (k && k < n && file[n - k - 1] == '/' && !strcmp(file + n - k, COMING[i].rel))
            at = i;
    }
    if (at < 0)
        return;
    *COMING[at].rel = 0;
    if (!line_room())
        return;
    Line *l = &C.l[C.n];
    time_t now = time(NULL);
    memset(l, 0, sizeof *l);
    l->room = r->id;
    l->quiet = 1;
    l->msg = -1;
    l->nr = NR;
    snprintf(l->name, sizeof l->name, "%s", COMING[at].from);
    strftime(l->at, sizeof l->at, "%H:%M", localtime(&now));
    l->text = strdup("the picture:");        /* only for the sessions */
    l->files = strdup(file);
    if (!l->text || !l->files) {
        free(l->text);
        free(l->files);
        return;
    }
    C.n++;
    deliver();
}

/* ordered: by the user, not by an agent; DROPPED: the user's own file */
enum { DROPPED = 2 };
static void picture_there(int room, const char *who, const char *file, const char *rel, const char *why, int ordered)
{
    Room *r = room_by_id(room);
    if (!r) {                           /* closed meanwhile */
        if (file)
            unlink(file);
        return;
    }
    if (!file) {
        char m[700];
        snprintf(m, sizeof m, "%s: %s", who, _(why));
        room_note(room, m);
        if (ordered)                    /* the user may sit at another machine */
            note_send(r, who, why);
        return;
    }
    chat_add(r->view, CHAT_PICTURE, file);
    picture_shown(room, who, file);
    chat_to_end(r->view);
    room_news(r);
    if (!rel && !strcasecmp(who, C.user))
        picture_tell(r, file);
    if (rel && *rel) {                  /* made or posted here: the others hear of it, from us only */
        picture_new(rel);
        SxJson *j = sx_json_new_object();
        sx_json_set(j, "pc", sx_json_new_string(link_here()));
        sx_json_set(j, "name", sx_json_new_string(who));
        sx_json_set(j, *r->name ? "room_picture" : "picture", sx_json_new_string(rel));
        if (ordered)
            sx_json_set(j, "ordered", sx_json_new_bool(1));
        if (ordered == DROPPED)
            sx_json_set(j, "dropped", sx_json_new_bool(1));
        room_into(j, r);
        link_send(j);
    }
}

/* ---- personas ---- */
static void persona_menu(SxWidget *w, void *d);
static void persona_next(void);
static int personas_hear(int room, const char *text, int by_user, const char *from_persona_id);

/* a linked machine's persona: what's for it is answered, and painted, there. A session of that name paints nothing */
static int far_has_persona(const char *name, size_t k, const char *pc, size_t len)
{
    static ChatPersona there[MAX_FAR_PERSONAS];
    int n = 0;
    for (int i = 0; i < C.n_far_p; i++)
        if (strlen(C.far_p[i].pc) == len && !strncasecmp(C.far_p[i].pc, pc, len))
            there[n++] = C.far_p[i].p;
    return persona_among(there, n, name, k);
}

static void plain_paint_check(int room, const char *who_name, const char *text)
{
    if (room_paused(room) || !text || !*text ||
        personas_elsewhere(text, link_here(), far_has_persona))
        return;
    char *copy = strdup(text), what[1200];
    if (copy && paint_order(copy, what, sizeof what, 1)) {
        ChatPersona plain = { 0 };
        snprintf(plain.name, sizeof plain.name, "%s", who_name && *who_name ? who_name : C.user);
        if (picture_may_in(room, plain.name, link_here()) && !paint_ask(&plain, room, what, !strcasecmp(plain.name, C.user)))
            room_note(room, _("Too many pictures queued."));
    }
    free(copy);
}

static int STOPPED;                     /* by Stop all */

static void persona_answered(const ChatPersona *answered, const char *answer, const char *why)
{
    ChatPersona self = *answered, *p = &self;       /* the next question overwrites the one handed in */
    int room = C.asking, ordered = C.asked_by_user, painted = C.asked_painted;
    Room *r = room_by_id(room);
    if (!r) {                           /* closed or cleared meanwhile */
        persona_next();
        return;
    }
    int halted = r->paused;             /* its line is shown, as a session's is; nothing follows from it */
    if (answer) {
        char *text = strdup(answer), what[1200], who[96];
        int pic = text && paint_order(text, what, sizeof what, 0);
        if (text && *text) {
            snprintf(who, sizeof who, "%s@%s", p->name, link_here());
            line_add(r, 0, NULL, p->name, link_here(), far_shade(p->name, link_here()), NULL, 0, 0, text);
            if (CODE.key && C.n)
                chat_work(r->view, C.l[C.n - 1].msg);
            far_send(r, p->name, text, NULL, 0, 0);
            after_line(r, NULL, who, text);
            personas_hear(room, text, 0, p->id);
        }
        if (pic && !halted && !painted && (ordered || picture_may_in(room, p->name, link_here())) && !paint_ask(p, room, what, ordered))
            room_note(room, _("Too many pictures queued."));
        free(text);
    } else if (!STOPPED) {
        char m[700];
        snprintf(m, sizeof m, "%s: %s", p->name, _(why));
        room_note(room, m);
        note_send(r, p->name, why);     /* whoever asked may sit at another machine */
    }
    STOPPED = 0;
    persona_next();
}

static int PERSONA_LATER;

static void persona_later(SxApp *a, void *d)
{
    (void) a, (void) d;
    PERSONA_LATER = 0;
    persona_next();
}

static int personas_talk(int all)
{
    if (persona_asked())
        return 1;
    for (int i = 0; all && i < C.n_called; i++)
        if (!room_paused(C.called[i].room))
            return 1;
    return 0;
}

static void code_seen(FILE *f, long room);
static void context_told(int tokens);
static long code_room(const ChatPersona *p, size_t other, int answer);

static void persona_next(void)
{
    int at = 0;
    while (at < C.n_called && room_paused(C.called[at].room))
        at++;
    if (at == C.n_called)
        return;
    if (paint_has_room()) {             /* the picture first, then the chat model again */
        if (!PERSONA_LATER)
            PERSONA_LATER = sx_after(C.app, 1000, persona_later, NULL);
        return;
    }
    if (CODE.key && !CODE.context_known) {      /* how much of the file fits */
        if (persona_context(C.app, context_told))
            return;
        if (persona_asked())
            return;                     /* its end comes here again */
    }
    CODE.context_known = 0;
    struct Called c = C.called[at];
    ChatPersona p = c.p;
    memmove(C.called + at, C.called + at + 1, sizeof *C.called * (size_t) (--C.n_called - at));
    char *chat = NULL, me[96];
    size_t n = 0;
    FILE *f = open_memstream(&chat, &n);
    if (!f)
        return;
    snprintf(me, sizeof me, "%s@", p.name);
    int from = C.n;
    for (int k = 0; from > 0 && k < 20;)
        --from, k += C.l[from].room == c.room && !C.l[from].quiet;
    for (int i = from; i < C.n; i++) {
        if (C.l[i].is_private || C.l[i].quiet || C.l[i].room != c.room)
            continue;
        Line l = C.l[i];
        l.files = NULL;                 /* a persona opens no files */
        if (!strncmp(l.name, me, strlen(me)))
            l.text = (char *) persona_words(l.text);
        line_put(f, &l);
    }
    if (CODE.key && fflush(f) == 0)
        code_seen(f, code_room(&p, n, TALK_TOKENS));
    fclose(f);
    int was = C.asking, was_by = C.asked_by_user, was_painted = C.asked_painted;
    C.asking = c.room;
    C.asked_by_user = c.by_user;
    C.asked_painted = c.painted;
    STOPPED = 0;
    if (chat && !persona_ask(C.app, &p, chat, persona_answered)) {     /* another one is answering: first again */
        C.asking = was;
        C.asked_by_user = was_by;
        C.asked_painted = was_painted;
        memmove(C.called + 1, C.called, sizeof *C.called * (size_t) C.n_called++);
        C.called[0] = c;
    }
    free(chat);
}

static int personas_hear(int room, const char *text, int by_user, const char *from_persona_id)
{
    ChatPersona hit[PERSONAS_IN];
    int k = personas_called(text, C.user, link_here(), hit, PERSONAS_IN);
    int painted = 0;
    for (int i = 0; i < k; i++) {
        if (from_persona_id && !strcmp(hit[i].id, from_persona_id))
            continue;
        int in = -1, waits = 0;
        for (int j = 0; j < C.n_in; j++)
            if (C.in[j].room == room && !strcmp(C.in[j].p.id, hit[i].id))
                in = j;
        if (in < 0 && C.n_in < PERSONAS_IN) {
            in = C.n_in++;
            C.in[in].p = hit[i];
            C.in[in].room = room;
            C.in[in].tick = sx_check_new(C.win, hit[i].name, 1);
            sx_check_on_menu(C.in[in].tick, persona_menu, NULL);
            state_show();
        }
        if (in < 0)
            continue;
        if (by_user)
            sx_check_set(C.in[in].tick, 1);
        for (int j = 0; j < C.n_called; j++)
            if (C.called[j].room == room && !strcmp(C.called[j].p.id, hit[i].id)) {
                waits = 1;
                C.called[j].by_user |= by_user;
            }
        if (!waits && C.n_called < PERSONAS_IN && sx_check_get(C.in[in].tick))
            C.called[C.n_called++] = (struct Called) { hit[i], room, by_user, 0 };
    }
    if (k == 1 && (!from_persona_id || strcmp(hit[0].id, from_persona_id))) {
        char *copy = strdup(text), what[1200];
        if (copy && paint_order(copy, what, sizeof what, 1) && !room_paused(room)) {
            painted = 1;
            for (int j = 0; j < C.n_called; j++)    /* one order, one picture: not another one with its answer */
                if (C.called[j].room == room && !strcmp(C.called[j].p.id, hit[0].id))
                    C.called[j].painted = 1;
            if ((by_user || picture_may_in(room, hit[0].name, link_here())) && !paint_ask(&hit[0], room, what, by_user))
                room_note(room, _("Too many pictures queued."));
        }
        free(copy);
    }
    persona_next();
    return painted;
}

static void after_line(Room *r, const char *sid, const char *who, const char *text)
{
    char tag[80];
    snprintf(tag, sizeof tag, "@%s", C.user);
    int ping = strcasestr(text, tag) != NULL, was = r->paused, lim = pause_limit();
    if (++r->alone >= lim)
        pause_put(r, 1);
    if (r->paused && !was)
        pause_tell(r->id, sid);
    if (!muted() && (ping || (r->paused && !was))) {
        char sum[160], body[500];
        if (r->paused && !was) {
            snprintf(sum, sizeof sum, "%s", _("AIchatSX paused"));
            snprintf(body, sizeof body, ngettext("Paused after %d line without you.", "Paused after %d lines without you.",
                                                (unsigned long) r->alone), r->alone);
        } else {
            snprintf(sum, sizeof sum, "%s", who);
            snprintf(body, sizeof body, "%.220s", text);
        }
        if (C.n_rooms > 1) {
            size_t k = strlen(sum);
            snprintf(sum + k, sizeof sum - k, "  ·  %s", room_label(r));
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
    const char *in = sx_json_str(sx_json_get(j, "room"));
    int other = in && *in;              /* not the first room: its own keys */
    const char *text = sx_json_str(sx_json_get(j, other ? "said" : "text"));
    const char *pic = sx_json_str(sx_json_get(j, other ? "room_picture" : "picture"));
    const SxJson *paused = sx_json_get(j, other ? "room_paused" : "paused");
    const char *put = sx_json_str(sx_json_get(j, "room_session"));
    const char *note = sx_json_str(sx_json_get(j, "persona_note"));
    const char *closed = sx_json_str(sx_json_get(j, "room_close"));
    const char *renamed = sx_json_str(sx_json_get(j, "room_rename"));
    const SxJson *state = sx_json_get(j, "pause_state");
    const char *face_who = sx_json_str(sx_json_get(j, "face_of")), *face = sx_json_str(sx_json_get(j, "face"));
    const SxJson *cleared = sx_json_get(j, "cleared_ago");
    int clear = sx_json_bool(sx_json_get(j, "clear"), 0);
    Room *r = NULL;
    if (text || pic || paused || put || note)
        if (!(r = room_far(j))) {       /* closed, or too many rooms: not into another one */
            sx_json_free(j);
            return;
        }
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
        far_personas(peer, from_pc, sx_json_get(j, "personas"));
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
    } else if (put && *put && target_pc && !strcasecmp(target_pc, link_here())) {
        for (int i = 0; i < C.ns; i++)
            if (!C.s[i].hidden && !strcasecmp(C.s[i].name, put)) {
                session_put(&C.s[i], r, 1);
                break;
            }
    } else if (state || cleared || clear) {     /* only a room that is here: none is made for it */
        char is[ROOM_NAME] = "";
        Room *c = !other || room_name(in, is, sizeof is) ? room_by_name(is) : NULL;
        int on = sx_json_bool(state, 0) != 0;
        enum { SAME = 3 };              /* s: no more apart than this, and we heard of it at the time */
        long long now = time(NULL), wiped = now - sx_json_int(cleared, 1000000000),
                  at = now - sx_json_int(sx_json_get(j, "pause_ago"), 1000000000);
        if (c && clear) {
            room_clear(c);
        } else if (c && cleared && wiped > c->cleared_at + SAME && wiped > c->said_at) {    /* missed, and nothing said since */
            room_clear(c);
            c->cleared_at = wiped;      /* not now, or it would wipe what the others said since */
        }
        if (c && state && at > c->paused_at + SAME && on != c->paused) {
            if (on)
                pause_tell(c->id, NULL);
            pause_put(c, on);
            c->paused_at = at;
            deliver();
            persona_next();
        }
        state_show();
    } else if (face_who && face && from_pc) {
        face_got(face_who, from_pc, face);
    } else if (closed && *closed) {
        char gone[ROOM_NAME];
        const char *t = sx_json_str(sx_json_get(j, "at"));
        long long at = t ? atoll(t) : time(NULL);
        Room *c = room_name(closed, gone, sizeof gone) ? room_by_name(gone) : NULL;
        if (c && c != C.room && c->made <= at)
            room_close((int) (c - C.room), at, NULL);
    } else if (renamed && *renamed) {
        char old[ROOM_NAME], new[ROOM_NAME] = "";
        const char *to = sx_json_str(sx_json_get(j, "to")), *t = sx_json_str(sx_json_get(j, "at"));
        long long at = t ? atoll(t) : time(NULL);
        Room *c = room_name(renamed, old, sizeof old) ? room_by_name(old) : NULL;
        Room *is = to && room_name(to, new, sizeof new) ? room_by_name(new) : NULL;
        if (c && c != C.room && c->made <= at && to && *new && strcmp(old, new)) {
            if (is && is != c)
                room_close((int) (c - C.room), at, is);
            else
                room_rename(c, new, at);    /* no list from here: a third machine could get it before the new name */
        }
    } else if (from_pc && name && note) {
        char why[160], m[500];
        name_clean(note, why, sizeof why);
        snprintf(m, sizeof m, "%s@%s: %s", name, from_pc, _(why));    /* another machine's words: English on the way */
        room_note(r->id, m);
    } else if (peer && name && pic) {
        if (*pic && picture_new(pic) && (sx_json_bool(sx_json_get(j, "ordered"), 0) || picture_may_in(r->id, name, from_pc ? from_pc : peer))) {
            if (sx_json_bool(sx_json_get(j, "dropped"), 0) && !strcasecmp(name, C.user))
                picture_coming(pic, from_pc ? from_pc : peer);
            paint_fetch(peer, pic, name, r->id);
        }
    } else if (from_pc && name && text) {
        int is_user = !strcasecmp(name, C.user);
        if (is_order && !is_user)
            is_order = is_private = 0;  /* only user GUI orders are trusted */
        if (is_private && (!target || !session_by_full(target))) {
            sx_json_free(j);
            return;                     /* private order for another machine: do not show here */
        }
        line_add(r, 0, NULL, name, from_pc, is_user ? 0 : far_shade(name, from_pc), target, is_order, is_private, text);
        if (is_user) {
            pause_put(r, 0);
            deliver();
            state_show();
            if (!is_private)
                personas_hear(r->id, text, 1, NULL);
        } else {
            char who[96];
            snprintf(who, sizeof who, "%s@%s", name, from_pc);
            after_line(r, NULL, who, text);
            personas_hear(r->id, text, 0, NULL);
        }
    } else if (paused) {
        int on = sx_json_bool(paused, 0) != 0;
        if (on && !r->paused)
            pause_tell(r->id, NULL);
        pause_put(r, on);
        deliver();
        state_show();
    }
    sx_json_free(j);
}

/* a job of AIcoveSX is done (aicovesx --job, jobs.c): its answer, as a line of that persona in the first room; its
 * pictures after it. Nobody asked in here: a @name in it calls no persona */
static char *job_done(const char *text, int *ok)
{
    SxJson *j = sx_json_parse(text, (size_t) -1, NULL), *pics = sx_json_get(j, "pictures");
    char name[64], who[120];
    snprintf(name, sizeof name, "%.60s", sx_json_str_or(sx_json_get(j, "name"), ""));
    const char *job = sx_json_str_or(sx_json_get(j, "job"), ""), *said = sx_json_str_or(sx_json_get(j, "text"), "");
    char *line = NULL;
    Room *r = &C.room[0];
    if (*sx_trim(name) && said[strspn(said, " \t\r\n")] && asprintf(&line, "%s\n\n%s", job, said) >= 0) {
        sx_trim(line);
        int room = r->id;
        *ok = 1;
        snprintf(who, sizeof who, "%s@%s", name, link_here());
        line_add(r, 0, NULL, name, link_here(), far_shade(name, link_here()), NULL, 0, 0, line);
        far_send(r, name, line, NULL, 0, 0);
        after_line(r, NULL, who, line);
        for (size_t i = 0; i < sx_json_len(pics) && i < 8; i++) {
            char full[420] = "", rel[160] = "", err[240] = "";
            if (paint_attach(sx_json_str(sx_json_at(pics, i)), full, sizeof full, rel, sizeof rel, err, sizeof err) == 0)
                picture_there(room, name, full, rel, NULL, 0);
        }
    }
    free(line);
    sx_json_free(j);
    return strdup(*ok ? "Posted." : "Not a job's result.");
}

/* ---- hub requests ---- */
#define NOT_IN "This session is not ticked in AIchatSX. Do not retry; continue with your work."

/* ---- --code: the pen, Invite…, and what goes to slynxedit ---- */
static int code_there(const Session *s)
{
    return s && !s->hidden && sx_check_get(s->tick);
}

static void pen_check(void)
{
    if (!CODE.key)
        return;
    const Session *only = NULL;
    int n = 0;
    for (int i = 0; i < C.ns; i++)
        if (code_there(&C.s[i]))
            only = &C.s[i], n++;
    if (!there(CODE.pen))
        *CODE.pen = 0;
    if (!*CODE.pen && n == 1) {   /* the only one: no need to choose */
        snprintf(CODE.pen, sizeof CODE.pen, "%s", only->id);
    }
    if (CODE.work && !there(CODE.worker))
        CODE.work = 0;                      /* it left: nobody to wait for */
    if (CODE.find && CODE.find->visible != (CODE.work != 0))
        sx_widget_show(CODE.find, CODE.work != 0);
    chat_work_state(C.room[0].view, *CODE.proposed != 0, CODE.work ? CODE.work_msg : 0, CODE.work);
}

static int work_held(void)                  /* the click's line waits its 2 seconds still */
{
    return HELD.text && HELD.msg == CODE.work_line;
}

/* which files have proposed changes that aren't decided: slynxedit knows. 1: another answer than before */
static int proposed_look(void)
{
    char *answer = NULL, was[sizeof CODE.proposed];
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string("waiting"));
    int r = hub_editor(j, &answer);
    memcpy(was, CODE.proposed, sizeof was);
    snprintf(CODE.proposed, sizeof CODE.proposed, "%s", r == 1 && answer ? answer : "");
    free(answer);
    return strcmp(was, CODE.proposed) != 0;
}

/* asked every second while something is undecided; else only by look(), once there was a proposal at all (Ctrl+Z in
 * slynxedit makes one undecided again) */
static void proposed_tick(SxApp *a, void *d)
{
    CODE.ticks = 0;
    if (proposed_look())
        pen_check();
    if (*CODE.proposed)
        CODE.ticks = sx_after(a, 1000, proposed_tick, d);
}

static void proposed_watch(void)
{
    if (CODE.key && CODE.suggested && !CODE.ticks)
        proposed_tick(C.app, NULL);
}

static void work_find(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (CODE.work)
        chat_show(C.room[0].view, chat_find(C.room[0].view, CODE.work_msg));
}

static void work_over(const char *id, int what)     /* it has done what the click asked for */
{
    if (CODE.work && CODE.work == what && !strcmp(CODE.worker, id) && !work_held()) {
        CODE.work = 0;
        state_show();
    }
}

/* the pencil and the eye on a session's message: it gets the pen and writes, or it checks; asked by a line of the user's */
static void work_clicked(SxWidget *w, int i, int action, void *d)
{
    (void) d;
    const Line *l = NULL;
    for (int k = 0; k < C.n; k++)
        if (line_at(&C.l[k], w, i))
            l = &C.l[k];
    Session *s = l ? session_by_id(l->sid) : NULL;
    if (CODE.work) {                        /* the lit one (chat.c lets no other through): not waited for any more */
        if (sx_now_ms() - CODE.work_at < 500)
            return;                         /* a double click */
        if (work_held()) {
            held_back();                    /* nobody has heard of it yet: as Esc */
            return;
        }
        CODE.work = 0;
        if (CODE.job.running)
            persona_stop(0);
        state_show();
        return;
    }
    char who[80] = "";
    if (s)
        snprintf(who, sizeof who, "%s", s->id);
    for (int i = 0; l && !s && i < C.n_in; i++) {       /* a persona's line has no session */
        char full[140];
        snprintf(full, sizeof full, "%s@%s", C.in[i].p.name, link_here());
        if (!strcmp(full, l->name))
            snprintf(who, sizeof who, PERSONA_ID "%s", C.in[i].p.id);
    }
    const char *name = there(who);
    if (!l || !name) {
        room_note(C.room[0].id, _("Not here any more, or not ticked."));
        return;
    }
    if (action == CHAT_A_CHECK && proposed_look() && !*CODE.proposed) {
        room_note(C.room[0].id, _("Everything is decided, nothing to check."));
        state_show();
        return;
    }
    char quote[140], t[700];
    size_t k = 0;
    const char *c = l->text;
    for (; *c && k < 90; c++)
        quote[k++] = (unsigned char) *c < ' ' ? ' ' : *c;
    while (*c && k && ((unsigned char) *c & 0xc0) == 0x80)      /* not in the middle of a letter */
        c--, k--;
    snprintf(quote + k, sizeof quote - k, "%s", *c ? "…" : "");
    snprintf(CODE.pen_was, sizeof CODE.pen_was, "%s", CODE.pen);
    if (action == CHAT_A_WRITE)
        snprintf(CODE.pen, sizeof CODE.pen, "%s", who);
    snprintf(CODE.about, sizeof CODE.about, action == CHAT_A_WRITE ? "write what your message of %s says: \"%s\"; propose it with --suggest"
             : "check the proposal with --proposal, clicked on your message of %s: \"%s\"", l->at, quote);
    if (action == CHAT_A_CHECK)
        snprintf(CODE.about + strlen(CODE.about), sizeof CODE.about - strlen(CODE.about), "; files: %s", CODE.proposed);
    snprintf(t, sizeof t, "@%s - %s it", name, action == CHAT_A_WRITE ? "write" : "check");
    CODE.work = action;
    CODE.work_at = sx_now_ms();
    snprintf(CODE.worker, sizeof CODE.worker, "%s", who);
    free(CODE.clicked);
    CODE.clicked = strdup(l->text);
    CODE.work_msg = chat_id(w, i);
    hold(&C.room[0], t);
    CODE.work_line = HELD.msg;
    state_show();
}

/* ---- a persona at the pencil or the eye: the file in front (or its selected lines) to its model (code.c), the answer into
 * slynxedit's second column, the words around it into the chat ---- */
static char *text_of(const char *path)
{
    char *t = NULL;
    size_t cap = 0;
    FILE *f = fopen(path, "re");
    if (f && getdelim(&t, &cap, 0, f) < 0 && !ferror(f)) {
        free(t);
        t = strdup("");
    }
    if (f)
        fclose(f);
    return t;
}

/* a file's text, or what's proposed for it, as slynxedit has it; copy: where, kept there for the proposal (else gone) */
static char *editor_text(const char *what, const char *path, char *copy, size_t n, char **said)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string(what));
    sx_json_set(j, "path", sx_json_new_string(path));
    char *at = NULL, *t = NULL;
    if (hub_editor(j, &at) == 1 && at) {
        t = text_of(at);
        if (copy)
            snprintf(copy, n, "%s", at);
        else
            unlink(at);
        free(at);
    } else {
        *said = at;
    }
    return t;
}

/* the file in front: path or new:1, the lines selected. NULL: fine, else why not (malloc'd) */
static char *code_front(char *path, size_t n, int *first, int *count)
{
    char *said = NULL, *rest;
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string("shown"));
    if (hub_editor(j, &said) != 1 || !said || !(rest = strchr(said, '\n')))
        return said ? said : strdup("slynxedit doesn't answer.");
    *rest++ = 0;
    snprintf(path, n, "%s", said);
    if (sscanf(rest, "%d %d", first, count) != 2)
        *first = *count = 0;
    free(said);
    return NULL;
}

/* in a talk: the file in front for a persona to read, only the selected lines when there are some */
static void code_seen(FILE *f, long room)
{
    char path[PATH_MAX];
    int first, count;
    char *why = code_front(path, sizeof path, &first, &count), *t = why ? NULL : editor_text("get", path, NULL, 0, &why);
    free(why);
    if (!t)
        return;
    const char *name = strrchr(path, '/');
    size_t n = strlen(t), most = room > 0 ? (size_t) room : 0, at = 0;
    int line = 1;
    if (n > most) {                     /* more than the model holds: around the selection, else from the start */
        const char *a = t;
        for (int i = 0; count && i < first && *a; i++)
            a += strcspn(a, "\n"), a += *a == '\n';
        at = (size_t) (a - t) > most / 4 ? (size_t) (a - t) - most / 4 : 0;
        while (at && at < n && t[at - 1] != '\n')
            at++;
        for (size_t i = 0; i < at; i++)
            line += t[i] == '\n';
        while (most && at + most < n && t[at + most - 1] != '\n')
            most--;
    }
    fprintf(f, "\n(The file open in the editor, %s", name ? name + 1 : "a new file");
    if (n > most)
        fprintf(f, ", from line %d, not all of it: too long for you", line);
    if (count)
        fprintf(f, "; the user has selected the lines %d to %d", first + 1, first + count);
    fprintf(f, ". Answer in words only: from here you can't change the file, so never say that you did. "
               "The user has a button that lets you write.)\n%.*s\n", (int) (at + most < n ? most : n - at), t + at);
    free(t);
}

/* bytes of a file that fit into the question, about three to a token: the persona's prompt, the rest of the question and the
 * answer are in there too */
static long code_room(const ChatPersona *p, size_t other, int answer)
{
    long tokens = CODE.context ? CODE.context : CONTEXT;
    return (tokens - answer - 500) * 3 - (long) (persona_prompt_size(p) + other);
}

static void code_go(SxApp *app, void *d);

static void context_told(int tokens)
{
    CODE.context = tokens;
    CODE.context_known = 1;
    if (CODE.job.running)
        code_go(C.app, NULL);
    else
        persona_next();
}

static void code_over(const char *note)
{
    if (note)
        room_note(C.room[0].id, note);
    if (*CODE.job.copy)
        unlink(CODE.job.copy);
    free((char *) CODE.job.a.name), free((char *) CODE.job.a.text), free((char *) CODE.job.a.chat), free((char *) CODE.job.a.about);
    int mine = persona_at(CODE.worker) && CODE.work_line == CODE.job.line;
    memset(&CODE.job, 0, sizeof CODE.job);
    if (mine)
        CODE.work = 0;
    state_show();
    persona_next();
}

static void code_says(const char *text)     /* its words, a line as any other */
{
    Room *r = &C.room[0];
    const char *name = CODE.job.p.name;
    char *t = strdup(text ? text : ""), who[140];
    if (t)
        sx_trim(t);
    if (t && *t) {
        line_add(r, 0, NULL, name, link_here(), far_shade(name, link_here()), NULL, 0, 0, t);
        if (C.n)
            chat_work(r->view, C.l[C.n - 1].msg);
        snprintf(who, sizeof who, "%s@%s", name, link_here());
        after_line(r, NULL, who, t);
    }
    free(t);
}

/* its new text to slynxedit; NULL: shown, else why not (malloc'd) */
static char *code_propose(const char *new)
{
    char tmp[PATH_MAX], *said = NULL;
    size_t n = strlen(new), at = 0;
    int fd = sx_runtime_path(tmp, sizeof tmp, "aichatsx-new-XXXXXX") ? mkostemp(tmp, O_CLOEXEC) : -1;
    if (fd < 0)
        return strdup("No room for the new text.");
    for (ssize_t k = 1; at < n && k > 0; at += k > 0 ? (size_t) k : 0)
        k = write(fd, new + at, n - at);
    int ok = close(fd) == 0 && at == n;
    SxJson *j = sx_json_new_object(), *bases = sx_json_new_array();
    sx_json_push(bases, sx_json_new_string(CODE.job.copy));
    sx_json_set(j, "do", sx_json_new_string("suggest"));
    sx_json_set(j, "path", sx_json_new_string(CODE.job.path));
    sx_json_set(j, "new", sx_json_new_string(tmp));
    sx_json_set(j, "bases", bases);
    if (ok)
        ok = hub_editor(j, &said) == 1;
    else
        sx_json_free(j);
    unlink(tmp);
    if (ok) {
        free(said);
        return NULL;
    }
    return said ? said : strdup("slynxedit doesn't answer.");
}

static void code_done(const ChatPersona *p, const char *answer, int cut, const char *why)
{
    (void) p;
    char t[800], *words = NULL, *new = NULL, *said = NULL;
    if (!CODE.work || !persona_at(CODE.worker) || CODE.work_line != CODE.job.line) {       /* not waited for any more */
        code_over(NULL);
        return;
    }
    const char *name = CODE.job.p.name;
    if (!answer) {
        snprintf(t, sizeof t, "%s: %s", name, _(why));
        code_over(t);
        return;
    }
    if (CODE.job.action == CHAT_A_CHECK) {
        code_says(answer);
        code_over(NULL);
        return;
    }
    why = NULL;
    new = code_answer(&CODE.job.a, answer, cut, &words, &why);
    if (new && !(said = code_propose(new))) {
        const CodeAsk *a = &CODE.job.a;
        if (a->count > 1)                   /* a forgotten selection shows */
            snprintf(t, sizeof t, _("%s: a proposal for %s, lines %d to %d."), name, a->name, a->first + 1, a->first + a->count);
        else if (a->count)
            snprintf(t, sizeof t, _("%s: a proposal for %s, line %d."), name, a->name, a->first + 1);
        else
            snprintf(t, sizeof t, _("%s: a proposal for %s."), name, a->name);
        CODE.suggested = 1;
        proposed_watch();
        proposed_look();
    } else {
        snprintf(t, sizeof t, "%s: %s", name, new ? _(said) : why ? _(why) : _("No code in the answer."));
    }
    if (new || why || !words)               /* else only talk: its words say so */
        room_note(C.room[0].id, t);
    if (words && !why && !said)             /* "Here is the new version", and there is none: no */
        code_says(words);
    free(words), free(new), free(said);
    code_over(NULL);
}

static long lines_size(const CodeAsk *a)       /* bytes of what is to be rewritten: the selected lines, else all */
{
    const char *p = a->text, *from;
    for (int i = 0; a->count && i < a->first && *p; i++)
        p += strcspn(p, "\n"), p += *p == '\n';
    from = p;
    for (int i = 0; a->count && i < a->count && *p; i++)
        p += strcspn(p, "\n"), p += *p == '\n';
    return a->count ? (long) (p - from) : (long) strlen(from);
}

static void code_go(SxApp *app, void *d)
{
    char *rules = NULL, *user = NULL, *proposed = NULL, *said = NULL;
    if (!CODE.work || !persona_at(CODE.worker) || CODE.work_line != CODE.job.line) {
        code_over(NULL);
        return;
    }
    if (persona_asked() || paint_has_room()) {      /* one after the other: another answer, a picture */
        sx_after(app, 1000, code_go, d);
        return;
    }
    if (CODE.job.action == CHAT_A_CHECK && !(proposed = editor_text("proposal", CODE.job.path, NULL, 0, &said))) {
        code_over(said ? _(said) : _("slynxedit doesn't answer."));
        free(said);
        return;
    }
    if (!CODE.context_known && persona_context(app, context_told)) {
        free(proposed);
        return;
    }
    CODE.context_known = 0;
    size_t other = strlen(CODE.job.a.chat) + strlen(CODE.job.a.about) + 1500;      /* with the rules (code.c) */
    long room = code_room(&CODE.job.p, other, proposed ? TALK_TOKENS : code_tokens(&CODE.job.a));
    CODE.job.a.room = room > 0 ? (int) room : 1;
    if (!proposed && lines_size(&CODE.job.a) > room) {
        code_over(CODE.job.a.count ? _("The selected part is too long for the model. Select fewer lines, then click the pencil again.")
                                   : _("This file is too long for the model. Select the part of the text to send, then click the pencil again."));
        return;
    }
    int ok = proposed ? code_check(&CODE.job.a, proposed, &rules, &user) : code_write(&CODE.job.a, &rules, &user);
    if (ok)
        persona_ask_code(app, &CODE.job.p, rules, user, proposed ? TALK_TOKENS : code_tokens(&CODE.job.a), code_done);
    else
        code_over(_("Not enough memory."));
    free(rules), free(user), free(proposed);
}

/* the click's line has gone out: what it is about */
static void code_begin(void)
{
    const struct InRoom *in = persona_at(CODE.worker);
    if (!in || CODE.job.running) {
        CODE.work = 0;
        room_note(C.room[0].id, in ? _("The model is still at the stopped one. Try again in a moment.") : _("Not here any more, or not ticked."));
        state_show();
        return;
    }
    CODE.job.line = CODE.work_line;
    CODE.job.p = in->p;
    CODE.job.action = CODE.work;
    CODE.job.running = 1;
    char *said = code_front(CODE.job.path, sizeof CODE.job.path, &CODE.job.a.first, &CODE.job.a.count);
    if (said) {
        code_over(said);
        free(said);
        return;
    }
    const char *name = strrchr(CODE.job.path, '/');
    CODE.job.a.name = strdup(name ? name + 1 : _("the new file"));
    if (!(CODE.job.a.text = editor_text("get", CODE.job.path, CODE.job.copy, sizeof CODE.job.copy, &said))) {
        code_over(said ? _(said) : _("slynxedit doesn't answer."));
        free(said);
        return;
    }
    char *chat = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&chat, &n);
    for (int i = C.n > 12 ? C.n - 12 : 0; f && i < C.n; i++) {
        Line l = C.l[i];
        l.files = l.about = NULL;
        if (!l.is_private && !l.quiet)
            line_put(f, &l);
    }
    if (f)
        fclose(f);
    CODE.job.a.chat = chat ? chat : strdup("");
    CODE.job.a.about = strdup(CODE.clicked ? CODE.clicked : "");
    code_go(C.app, NULL);
}

static void invite_session(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int tp = (int) (intptr_t) d;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].pid == tp || C.s[i].term_pid == tp) {
            Session *s = &C.s[i];
            s->hidden = 0;
            s->called_at = 0;
            sx_check_set(s->tick, 1);
            char t[400];
            snprintf(t, sizeof t, _("%s is invited."), s->name);
            room_note(s->room, t);
            ticked(s->tick, NULL);
            return;
        }
}

static void invite_persona(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int k = (int) (intptr_t) d, in = -1;
    if (k >= C.n_mine)
        return;
    for (int i = 0; i < C.n_in; i++)
        if (!strcmp(C.in[i].p.id, C.mine[k].id))
            in = i;
    if (in < 0 && C.n_in < PERSONAS_IN) {
        in = C.n_in++;
        C.in[in].p = C.mine[k];
        C.in[in].room = C.room[0].id;
        C.in[in].tick = sx_check_new(C.win, C.mine[k].name, 1);
        sx_check_on_menu(C.in[in].tick, persona_menu, NULL);
    }
    if (in >= 0)
        sx_check_set(C.in[in].tick, 1);
    state_show();
    sx_window_focus(C.win, C.input);
}

static const struct { const char *prog, *name, *first; } AGENT[] = {   /* first: the option before the first words */
    { "claude", "Claude", NULL }, { "agy", "agy", "-i" }, { "codex", "Codex", NULL },
};

/* a new one, in a terminal of its own in the project's folder; discover_terms() finds it there */
static void invite_new(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int k = (int) (intptr_t) d, n = 0;
    char call[PATH_MAX + 400], t[600];
    if (CODE.n_started == MAX_SESSIONS)
        return;
    code_call(call, sizeof call);
    char *argv[8];
    argv[n++] = "slynxterm";
    argv[n++] = "-d";
    argv[n++] = CODE.dir;
    argv[n++] = "-e";
    argv[n++] = (char *) AGENT[k].prog;
    if (AGENT[k].first)
        argv[n++] = (char *) AGENT[k].first;
    argv[n++] = call;
    argv[n] = NULL;
    pid_t p = fork();
    if (p == 0) {
        setsid();
        sx_close_from(3);
        execvp(argv[0], argv);
        _exit(127);
    }
    if (p > 0)
        CODE.started[CODE.n_started++] = p;
    snprintf(t, sizeof t, p > 0 ? _("%s starts in a terminal of its own. It may ask there first whether it may run the chat's command.")
                                : _("%s couldn't be started."), AGENT[k].name);
    room_note(C.room[0].id, t);
}

static void invite_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    discover_terms();
    personas_look();
    SxMenu *m = sx_menu_new(C.app);
    for (int i = 0; i < C.ns; i++) {
        Session *s = &C.s[i];
        if (code_there(s) || (s->wait_fd < 0 && !hub_term_has_agent(s->term_pid)))
            continue;                       /* here already, or a terminal with only a shell */
        sx_menu_add(m, s->name, invite_session, (void *) (intptr_t) (s->term_pid ? s->term_pid : s->pid));
    }
    if (!sx_menu_count(m)) {
        sx_menu_add(m, _("No running sessions"), NULL, NULL);
        sx_menu_disable(m, 0);
    }
    sx_menu_add_separator(m);
    for (size_t i = 0; i < sizeof AGENT / sizeof *AGENT; i++)
        if (sx_in_path(AGENT[i].prog) && sx_in_path("slynxterm")) {
            char t[120];
            snprintf(t, sizeof t, _("Start %s"), AGENT[i].name);
            sx_menu_add(m, t, invite_new, (void *) (intptr_t) i);
        }
    SxMenu *sub = sx_menu_new(C.app);
    for (int i = 0; i < C.n_mine; i++)
        sx_menu_add(sub, C.mine[i].name, invite_persona, (void *) (intptr_t) i);
    if (sx_menu_count(sub)) {
        sx_menu_add_sub(m, _("Personas"), sub);
    } else {
        sx_menu_free(sub);
        sx_menu_add(m, _("No personas"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 0);
}

static int base_is(const struct Base *b, const char *id, const char *path)
{
    return !strcmp(b->id, id) && !strcmp(b->path, path);
}

static void base_drop(int i)
{
    unlink(CODE.base[i].copy);
    memmove(&CODE.base[i], &CODE.base[i + 1], sizeof *CODE.base * (size_t) (--CODE.n_base - i));
}

/* --files, --get FILE, --proposal FILE, --suggest FILE NEW (text: the two paths, a line each) */
static char *code_asked(const char *what, const Session *s, const char *text, int *ok)
{
    char *answer = NULL, path[PATH_MAX], new[PATH_MAX] = "";
    if (!CODE.key)
        return strdup("Only in the chat beside slynxedit (aichatsx --code KEY).");
    if (!code_there(s))
        return strdup(s ? NOT_IN : "Not in this chat yet (join with aichatsx --code KEY --wait).");
    size_t k = strcspn(text, "\n");
    snprintf(path, sizeof path, "%.*s", (int) k, text);
    if (text[k])
        snprintf(new, sizeof new, "%s", text + k + 1);
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string(what));
    sx_json_set(j, "path", sx_json_new_string(path));
    if (!strcmp(what, "suggest")) {
        SxJson *bases = sx_json_new_array();
        int have = 0;
        for (int i = 0; i < CODE.n_base; i++)
            if (base_is(&CODE.base[i], s->id, path))
                sx_json_push(bases, sx_json_new_string(CODE.base[i].copy)), have++;
        sx_json_set(j, "bases", bases);
        if (strcmp(CODE.pen, s->id) || !have) {
            sx_json_free(j);
            const char *pen = there(CODE.pen);
            char t[260];
            snprintf(t, sizeof t, strcmp(CODE.pen, s->id) ? "Not proposed: %s has the pen. Say in the chat what you would write; the user gives you the pen with a click."
                                                          : "Not proposed: read the file with --get first, the proposal is made from that text.",
                     pen ? pen : "nobody");
            return strdup(t);
        }
        sx_json_set(j, "new", sx_json_new_string(new));
    }
    int r = hub_editor(j, &answer);
    *ok = r == 1;
    if (r < 0) {
        free(answer);
        return strdup("slynxedit doesn't answer.");
    }
    if (r == 1 && !strcmp(what, "get") && answer) {     /* its copy: what this session has read */
        int n = 0, first = 0;
        for (int i = CODE.n_base - 1; i >= 0; i--)
            if (base_is(&CODE.base[i], s->id, path))
                first = i, n++;
        if (n >= BASES_EACH)
            base_drop(first);
        else if (CODE.n_base == MOST_BASES)
            base_drop(0);
        struct Base *b = &CODE.base[CODE.n_base++];
        snprintf(b->id, sizeof b->id, "%s", s->id);
        snprintf(b->path, sizeof b->path, "%s", path);
        snprintf(b->copy, sizeof b->copy, "%s", answer);
    }
    if (r == 1 && !strcmp(what, "suggest")) {
        char t[PATH_MAX + 200];
        const char *name = strrchr(path, '/');
        CODE.suggested = 1;
        proposed_watch();
        proposed_look();
        snprintf(t, sizeof t, _("%s: a proposal for %s."), s->name, name ? name + 1 : _("the new file"));
        room_note(C.room[0].id, t);
        work_over(s->id, CHAT_A_WRITE);
        state_show();
    }
    return answer;
}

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
        int any = 0;
        for (int i = 0; i < C.n; i++) {
            if (C.l[i].room != s->room || (C.l[i].is_private && strcasecmp(C.l[i].target, me)))
                continue;
            line_put(f, &C.l[i]);
            any = 1;
        }
        if (!any)
            fputs("(no messages)\n", f);
        fclose(f);
        s->seen = C.n, s->told = 1;
        return out;
    }
    *ok = 0;
    Session *s = session_by_id(id);
    if (!strcmp(what, "files") || !strcmp(what, "get") || !strcmp(what, "proposal") || !strcmp(what, "suggest"))
        return code_asked(what, s, text, ok);
    if (!strcmp(what, "picture")) {
        if (!s)
            return strdup("Not in AIchatSX yet (join with aichatsx --wait).");
        if (s->hidden || !sx_check_get(s->tick))
            return strdup(NOT_IN);
        char full[420] = "", rel[160] = "", err[240] = "", who[96];
        full_name(s, who, sizeof who);
        if (picture_may(who) != 1)
            return strdup("Not posted: no more than 2 pictures a minute. Do not retry now.");
        if (paint_attach(text, full, sizeof full, rel, sizeof rel, err, sizeof err) != 0)
            return strdup(*err ? err : "Cannot attach image.");
        *ok = 1;
        picture_there(s->room, s->name, full, rel, NULL, 0);
        return strdup("Posted.");
    }
    if (!strcmp(what, "job"))
        return job_done(text, ok);
    if (strcmp(what, "say"))
        return strdup("unknown request");
    if (!s)
        return strdup("Not in AIchatSX yet (join with aichatsx --wait).");
    if (s->hidden || !sx_check_get(s->tick))
        return strdup(NOT_IN);
    if (!text[strspn(text, " \t\r\n")])
        return strdup("no text");
    Room *r = room_by_id(s->room);
    char *line = strdup(text), who[96];
    if (!line || !r) {
        free(line);
        return NULL;
    }
    *ok = 1;
    int room = r->id;
    sx_trim(line);
    snprintf(who, sizeof who, "%s@%s", s->name, link_here());
    line_add(r, s->pid, s->id, s->name, link_here(), s->shade, NULL, 0, 0, line);
    if (CODE.key && C.n && !strcmp(C.l[C.n - 1].sid, s->id)) {
        chat_work(r->view, C.l[C.n - 1].msg);
        work_over(s->id, CHAT_A_CHECK);
    }
    far_send(r, s->name, line, NULL, 0, 0);
    after_line(r, s->id, who, line);
    if (!personas_hear(room, line, 0, NULL))
        plain_paint_check(room, s->name, line);
    free(line);
    if (room_paused(room))
        return strdup("Shown to the user. AIchatSX is paused: not delivered until resumed.");
    return strdup("Delivered.");
}

/* ---- raise a session's terminal ---- */
static int line_at(const Line *l, const SxWidget *view, int msg)
{
    const Room *r = room_by_id(l->room);
    return r && r->view == view && l->msg == msg;
}

static void head_clicked(SxWidget *w, int i, void *d)
{
    (void) d;
    int pid = 0;
    for (int k = 0; k < C.n; k++)
        if (line_at(&C.l[k], w, i)) {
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

/* ---- a persona's right-click: "Message…" and "Picture…" start a line to it in the input ---- */
static char MESSAGE_LINE[140], PICTURE_LINE[240];

static void picture_line(const ChatPersona *p, const char *pc)
{
    snprintf(MESSAGE_LINE, sizeof MESSAGE_LINE, "@%s@%s ", p->id, pc);
    /* its name again: only then its looks and LoRA are used (paint.c in_it) */
    snprintf(PICTURE_LINE, sizeof PICTURE_LINE, "@%s@%s picture: %.*s ", p->id, pc, (int) strcspn(p->name, " "), p->name);
}

static void menu_line_cb(SxMenu *m, int item, void *line)
{
    (void) m, (void) item;
    const char *text = sx_textbox_get(C.input);
    size_t n = strlen(text);
    char t[250];
    snprintf(t, sizeof t, "%s%s", n && text[n - 1] != '\n' ? "\n" : "", (const char *) line);     /* an order starts its line */
    sx_textbox_replace_bytes(C.input, n, n, t);
    sx_window_focus(C.win, C.input);
}

static void menu_lines(SxMenu *m)
{
    sx_menu_add(m, _("Message…"), menu_line_cb, MESSAGE_LINE);
    sx_menu_add(m, _("Picture…"), menu_line_cb, PICTURE_LINE);
}

static void persona_menu(SxWidget *w, void *d)
{
    (void) d;
    for (int i = 0; i < C.n_in; i++) {
        if (C.in[i].tick != w)
            continue;
        picture_line(&C.in[i].p, link_here());
        SxMenu *m = sx_menu_new(C.app);
        menu_lines(m);
        sx_menu_on_done(m, menu_free_cb, NULL);
        sx_menu_popup_at_pointer(m, 1);
        return;
    }
}

/* who wrote a line (name@machine) is a persona, here or linked: the two lines are for it */
static int picture_of(const char *who)
{
    char full[140];
    for (int i = 0; i < C.n_mine + C.n_far_p; i++) {
        const ChatPersona *p = i < C.n_mine ? &C.mine[i] : &C.far_p[i - C.n_mine].p;
        const char *pc = i < C.n_mine ? link_here() : C.far_p[i - C.n_mine].pc;
        snprintf(full, sizeof full, "%s@%s", p->name, pc);
        if (strcasecmp(full, who))
            continue;
        picture_line(p, pc);
        return 1;
    }
    return 0;
}

/* ---- the icon in a picture's corner saves it, as in slynxart ---- */
static int CHOOSING;

static void picture_saved(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) out;
    char t[4200];
    snprintf(t, sizeof t, code ? _("Couldn't save %s.") : _("Saved: %s"), (char *) d);
    room_note(C.room[C.open].id, t);
    free(d);
}

static void picture_chosen(SxApp *a, int code, const char *out, void *d)
{
    char *from = d, path[4096];
    CHOOSING = 0;
    if (code == 0 && out && *out) {
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
        const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
        if (!dot || dot < slash)
            sx_add_ending(path, sizeof path, strrchr(from, '.'));
        char *keep = strdup(path), *cp[] = { "cp", "--", from, path, NULL };
        if (keep && sx_run_async(a, cp, NULL, NULL, SX_RUN_QUIET, picture_saved, keep) < 0)
            picture_saved(a, 1, NULL, keep);
    }
    free(from);
}

static void picture_save(SxWidget *w, const char *file, void *d)
{
    (void) w, (void) d;
    const char *home = getenv("HOME");
    char *from = strdup(file), *name = from ? strrchr(from, '/') : NULL;
    char *argv[] = { "millersx", "--choose", "save", name ? name + 1 : "picture", (char *) (home ? home : "/"), NULL };
    if (!CHOOSING && name && sx_run_async(C.app, argv, NULL, NULL, SX_RUN_QUIET, picture_chosen, from) >= 0)
        CHOOSING = 1;
    else
        free(from);
}

static void msg_context(SxWidget *w, int i, SxMenu *m, void *d)
{
    (void) d;
    const Line *l = NULL;
    for (int k = 0; k < C.n; k++)
        if (line_at(&C.l[k], w, i))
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
    if (!MENU_LOCAL && !far_by_full(MENU_TARGET) && picture_of(MENU_TARGET)) {      /* an order reaches sessions only */
        menu_lines(m);
        return;
    }
    char label[240];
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
    const Session *to = C.ord.local ? session_by_full(C.ord.target) : NULL;
    const FarSession *far = C.ord.local ? NULL : far_by_full(C.ord.target);
    Room *r = room_by_id(to ? to->room : far ? far->room : C.room[C.open].id);
    if (!r)
        r = &C.room[0];
    held_go();
    line_add(r, 0, NULL, C.user, link_here(), 0, C.ord.target, 1, priv, text);
    if (!C.ord.local || !priv)
        far_send(r, C.user, text, C.ord.target, 1, priv);
    chat_to_end(r->view);
    pause_put(r, 0);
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
    char title[240];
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

/* ---- the personas: this machine's, then a submenu for each linked one's ---- */
static char CALL[MOST_PERSONAS + MAX_FAR_PERSONAS][132];    /* what the open menu's items write */
static int N_CALL;

static void call_chosen(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    const char *text = sx_textbox_get(C.input);
    size_t from, to;
    char t[140];
    sx_textbox_selection(C.input, &from, &to);
    snprintf(t, sizeof t, "%s@%s ", to && !strchr(" \t\n", text[to - 1]) ? " " : "", CALL[(intptr_t) d]);
    sx_textbox_replace_bytes(C.input, to, to, t);
    sx_window_focus(C.win, C.input);
}

static void call_add(SxMenu *m, const ChatPersona *p, const char *pc)
{
    if (N_CALL == (int) (sizeof CALL / sizeof *CALL))
        return;
    snprintf(CALL[N_CALL], sizeof CALL[0], "%s@%s", p->id, pc);
    sx_menu_add(m, p->name, call_chosen, (void *) (intptr_t) N_CALL++);
}

/* one machine linked under two names tells its personas twice: each stays until its own link drops */
static int far_p_again(int at)
{
    for (int i = 0; i < at; i++)
        if (!strcasecmp(C.far_p[i].pc, C.far_p[at].pc) && !strcasecmp(C.far_p[i].p.id, C.far_p[at].p.id))
            return 1;
    return 0;
}

static void personas_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    personas_look();
    N_CALL = 0;
    SxMenu *m = sx_menu_new(C.app);
    for (int i = 0; i < C.n_mine; i++)
        call_add(m, &C.mine[i], link_here());
    for (const char *pc = "", *next; ; pc = next) {     /* by the machines' names: they come in any order */
        next = NULL;
        for (int i = 0; i < C.n_far_p; i++)
            if (strcasecmp(C.far_p[i].pc, pc) > 0 && (!next || strcasecmp(C.far_p[i].pc, next) < 0))
                next = C.far_p[i].pc;
        if (!next)
            break;
        if (!*pc && C.n_mine)
            sx_menu_add_separator(m);
        SxMenu *sub = sx_menu_new(C.app);
        for (int i = 0; i < C.n_far_p; i++)
            if (!strcasecmp(C.far_p[i].pc, next) && !far_p_again(i))
                call_add(sub, &C.far_p[i].p, next);
        sx_menu_add_sub(m, next, sub);
    }
    if (!sx_menu_count(m)) {
        sx_menu_add(m, _("No personas"), NULL, NULL);
        sx_menu_disable(m, 0);
    }
    sx_menu_on_done(m, menu_free_cb, NULL);
    sx_menu_popup_at_pointer(m, 0);
}

/* ---- files dropped onto the window: tags above the input line, sent with the next line ---- */
static void files_free(Files *f)
{
    for (int i = 0; i < f->n; i++)
        free(f->v[i]);
    f->n = 0;
}

/* 0: no room for it (or it is there already) */
static int files_put(Files *f, const char *path)
{
    for (int i = 0; i < f->n; i++)
        if (!strcmp(f->v[i], path))
            return 1;
    if (f->n == MOST_FILES || !(f->v[f->n] = strdup(path)))
        return 0;
    f->n++;
    return 1;
}

static void file_name(const char *path, char *out, size_t n)
{
    const char *s = strrchr(path, '/');
    snprintf(out, n, "%s", s && s[1] ? s + 1 : path);
    for (char *c = out; *c; c++)        /* a name may hold a newline: it would look like another line */
        if ((unsigned char) *c < ' ')
            *c = '?';
}

/* text, and a line for each file below it: what the room shows, here and on the linked machines */
static char *with_files(const char *text, const Files *f)
{
    char *out = NULL, name[256];
    size_t n = 0;
    FILE *m = open_memstream(&out, &n);
    if (!m)
        return NULL;
    fputs(text, m);
    for (int i = 0; f && i < f->n; i++) {
        struct stat st;
        file_name(f->v[i], name, sizeof name);
        fprintf(m, "%s%s%s", *text || i ? "\n" : "", paint_takes(f->v[i]) ? "[picture] " :
                stat(f->v[i], &st) == 0 && S_ISDIR(st.st_mode) ? "[folder] " : "[file] ", name);
    }
    fclose(m);
    return out;
}

static void tags_show(void)
{
    SxApp *a = C.app;
    for (int i = 0; i < MOST_FILES; i++) {
        if (i < ADD.f.n) {
            char name[256], fit[256], t[270];
            file_name(ADD.f.v[i], name, sizeof name);
            sx_text_fit_middle(a, a->font, name, sx_pt(a, 120), fit, sizeof fit);
            snprintf(t, sizeof t, "%s  ×", fit);
            sx_button_set_text(ADD.tag[i], t);
            sx_widget_tip(ADD.tag[i], ADD.f.v[i]);
        }
        sx_widget_show(ADD.tag[i], i < ADD.f.n);
    }
    sx_window_relayout(C.win);
}

static void tag_clicked(SxWidget *w, void *d)
{
    (void) w;
    int i = (int) (intptr_t) d;
    if (i >= ADD.f.n)
        return;
    free(ADD.f.v[i]);
    memmove(ADD.f.v + i, ADD.f.v + i + 1, sizeof *ADD.f.v * (size_t) (--ADD.f.n - i));
    tags_show();
    sx_window_focus(C.win, C.input);
}

static void dropped(SxWindow *w, char **paths, int n, void *d)
{
    (void) d;
    int all = 1;
    for (int i = 0; i < n; i++)
        all &= files_put(&ADD.f, paths[i]);
    if (!all) {
        char t[240];
        snprintf(t, sizeof t, _("No more than %d files in one message."), MOST_FILES);
        room_note(C.room[C.open].id, t);
    }
    tags_show();
    sx_window_present(w);               /* the next thing is a line to them */
    sx_window_focus(w, C.input);
}

/* ---- user input ---- */
/* the user's line, typed here or on the phone (pc "phone"). files: with it, NULL none. Pictures go into the chat and to
 * the linked machines; of other files our sessions get the path, everybody else the name */
static void code_begin(void);

/* --code: with one persona there and nobody else a line needs no @name. malloc'd, NULL: as it is */
static char *code_for_one(const char *text)
{
    int one = -1, n = 0;
    ChatPersona hit[1];
    char *out = NULL;
    for (int i = 0; i < C.ns; i++)
        n += !C.s[i].hidden && sx_check_get(C.s[i].tick);
    for (int i = 0; i < C.n_in; i++)
        if (sx_check_get(C.in[i].tick))
            one = i, n++;
    if (!CODE.key || n != 1 || one < 0 || personas_called(text, C.user, link_here(), hit, 1))
        return NULL;
    return asprintf(&out, "@%s %s", C.in[one].p.id, text) < 0 ? NULL : out;
}

static void user_says(Room *r, const char *pc, const char *said, const Files *files)
{
    int room = r->id, n_pics = 0;
    char full[MOST_FILES][420], rel[MOST_FILES][160], *text = with_files(said, files), *paths = NULL;
    if (!text)
        return;
    if (files && files->n) {
        size_t k = 0;
        FILE *m = open_memstream(&paths, &k);
        for (int i = 0; m && i < files->n; i++) {
            char err[240];
            int pic = paint_takes(files->v[i]) &&
                      paint_attach(files->v[i], full[n_pics], sizeof *full, rel[n_pics], sizeof *rel, err, sizeof err) == 0;
            if (i)
                fputc('\n', m);
            for (const char *c = pic ? full[n_pics] : files->v[i]; *c; c++)    /* a line break in a name: no second path */
                fputc((unsigned char) *c < ' ' ? '?' : *c, m);
            n_pics += pic;
        }
        if (m)
            fclose(m);
    }
    int before = C.n;
    line_add(r, 0, NULL, C.user, pc, 0, NULL, 0, 0, text);
    if (C.n > before && CODE.said_work)
        C.l[C.n - 1].about = strdup(CODE.about);
    if (C.n > before)
        C.l[C.n - 1].files = paths;
    else
        free(paths);
    far_send(r, C.user, text, NULL, 0, 0);
    for (int i = 0; i < n_pics; i++)
        picture_there(room, C.user, full[i], rel[i], NULL, DROPPED);
    chat_to_end(r->view);
    pause_put(r, 0);
    deliver();
    state_show();
    if (CODE.said_work && persona_at(CODE.worker)) {    /* a click on a persona's message: it gets the file, not only the chat */
        code_begin();
        free(text);
        return;
    }
    char *to = code_for_one(text);
    if (!personas_hear(room, to ? to : text, 1, NULL))
        plain_paint_check(room, C.user, text);
    free(to);
    free(text);
}

/* ---- the user's line waits a moment before it goes out: Esc takes it back into the input line. Until then only the
 * view has it, no session, machine, phone or persona ---- */
#define HELD_MS 2000

/* out of the view; its text, the caller's to free */
static char *held_take(void)
{
    char *text = HELD.text;
    Room *r = room_by_id(HELD.room);
    int at = r ? chat_find(r->view, HELD.msg) : -1;
    if (at >= 0) {
        chat_remove(r->view, at);
        for (int i = 0; i < C.n; i++)       /* what came in meanwhile moves up */
            if (C.l[i].room == r->id && C.l[i].msg > at)
                C.l[i].msg--;
    }
    if (HELD.timer)
        sx_after_cancel(C.app, HELD.timer);
    HELD.text = NULL;
    HELD.timer = 0;
    return text;
}

/* now, before what comes next: another line, an order, Pause (a line of the user ends it), Clear, the window closing */
static void held_go(void)
{
    if (!HELD.text)
        return;
    int room = HELD.room;
    CODE.said_work = CODE.work && work_held();
    char *text = held_take();
    Room *r = room_by_id(room);
    Files files = HELD.files;
    HELD.files.n = 0;
    if (r)
        user_says(r, link_here(), text, &files);
    CODE.said_work = 0;
    files_free(&files);
    free(text);
}

static void held_due(SxApp *a, void *d)
{
    (void) a, (void) d;
    HELD.timer = 0;
    held_go();
}

static void hold(Room *r, const char *text)
{
    held_go();
    if (!(HELD.text = strdup(text)))
        return;
    HELD.files = ADD.f;
    ADD.f.n = 0;
    tags_show();
    char *shown = with_files(text, &HELD.files);
    char me[140], head[220], at[8];
    time_t now = time(NULL);
    strftime(at, sizeof at, "%H:%M", localtime(&now));
    snprintf(me, sizeof me, "%s@%s", C.user, link_here());
    snprintf(head, sizeof head, "%s  %s", me, at);
    int i = chat_add_from(r->view, head, 0, shown ? shown : text);
    free(shown);
    chat_set_face(r->view, i, face_of(me));
    chat_waits(r->view, i, _("Esc: edit"));
    chat_to_end(r->view);
    HELD.room = r->id;
    HELD.msg = chat_id(r->view, i);
    HELD.timer = sx_after(C.app, HELD_MS, held_due, NULL);
}

/* back into the input line, before what was typed since, in the room it was written in */
static int held_back(void)
{
    if (!HELD.text)
        return 0;
    int room = HELD.room;
    if (CODE.work && HELD.msg == CODE.work_line) {      /* a click's line: as if it hadn't been */
        free(held_take());
        snprintf(CODE.pen, sizeof CODE.pen, "%s", CODE.pen_was);
        CODE.work = 0;
        state_show();
        return 1;
    }
    char *text = held_take(), *all = NULL;
    const char *since = sx_textbox_get(C.input);
    Files late = ADD.f;                 /* dropped since then: after the ones that come back */
    ADD.f = HELD.files;
    HELD.files.n = 0;
    for (int i = 0; i < late.n; i++)
        files_put(&ADD.f, late.v[i]);
    files_free(&late);
    tags_show();
    if (asprintf(&all, "%s%s%s", text, *text && *since ? "\n" : "", since) >= 0) {
        sx_textbox_set(C.input, all);
        sx_textbox_cursor_end(C.input);
        free(all);
    }
    free(text);
    for (int i = 0; i < C.n_rooms; i++)
        if (C.room[i].id == room && i != C.open)
            room_show(i);
    sx_window_focus(C.win, C.input);
    return 1;
}

static void win_close(SxWindow *w, void *d)
{
    (void) d;
    held_go();
    sx_window_close(w);
}

/* a checkbox from the phone, as a click on it here: {"tick":name,"pc":machine,"room":name,
 * "persona":false,"on":true}. A persona may sit in several rooms, and be called as a session is */
static void phone_tick(const SxJson *j, const char *name)
{
    const char *pc = sx_json_str_or(sx_json_get(j, "pc"), "");
    const Room *r = room_by_name(sx_json_str_or(sx_json_get(j, "room"), ""));
    int on = sx_json_bool(sx_json_get(j, "on"), -1), here = !strcasecmp(pc, link_here());
    int persona = sx_json_bool(sx_json_get(j, "persona"), 0);
    if (!r || on < 0)
        return;
    for (int i = 0; here && !persona && i < C.ns; i++)
        if (!C.s[i].hidden && C.s[i].room == r->id && !strcmp(C.s[i].name, name)) {
            sx_check_set(C.s[i].tick, on);
            ticked(C.s[i].tick, NULL);
            return;
        }
    for (int i = 0; here && persona && i < C.n_in; i++)
        if (C.in[i].room == r->id && !strcmp(C.in[i].p.name, name)) {
            sx_check_set(C.in[i].tick, on);
            state_show();
            return;
        }
    for (int i = 0; !here && !persona && i < C.n_far; i++)
        if (C.far[i].room == r->id && !strcmp(C.far[i].name, name) && !strcasecmp(C.far[i].pc, pc)) {
            sx_check_set(C.far[i].tick, on);
            far_ticked(C.far[i].tick, NULL);
            state_show();
            return;
        }
}

/* from the phone: a line {"say":text,"room":name}, only into a room that is there; a checkbox; {"new_room":name} */
static void phone_got(const SxJson *j)
{
    const char *tick = sx_json_str(sx_json_get(j, "tick")), *make = sx_json_str(sx_json_get(j, "new_room"));
    char name[ROOM_NAME];
    if (tick) {
        phone_tick(j, tick);
        return;
    }
    if (make) {
        if (room_name(make, name, sizeof name) && strcasecmp(name, "Main"))
            room_get(name);
        return;
    }
    const char *say = sx_json_str(sx_json_get(j, "say")), *in = sx_json_str_or(sx_json_get(j, "room"), "");
    Room *r = say && strlen(say) <= 8000 ? room_by_name(in) : NULL;
    char *text = r ? strdup(say) : NULL;
    if (!text)
        return;
    char *to = text;
    for (const char *c = text; *c; c++)
        if ((unsigned char) *c >= ' ' || *c == '\n' || *c == '\t')
            *to++ = *c;
    *to = 0;
    sx_trim(text);
    if (*text) {
        user_says(r, "phone", text, NULL);
        if (r != &C.room[C.open])
            room_news(r);
    }
    free(text);
}

static void send_line(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *text = strdup(sx_textbox_get(C.input));
    if (!text)
        return;
    sx_trim(text);
    if (*text || ADD.f.n) {
        sx_textbox_set(C.input, "");
        hold(&C.room[C.open], text);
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
    if (ks == XK_Escape && held_back())
        return 1;
    size_t from, to;
    return (state & ControlMask) && (ks == XK_c || ks == XK_C) && !sx_textbox_selection(C.input, &from, &to) &&
           chat_copy_marked(C.room[C.open].view);
}

static int input_height(void)
{
    SxApp *a = C.app;
    int least = sx_control_height(a), most = C.win->h - 3 * least - sx_pt(a, 90);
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
    held_go();
    Room *r = &C.room[C.open];
    pause_put(r, !r->paused);
    if (r->paused)
        pause_tell(r->id, NULL);
    far_send(r, NULL, NULL, NULL, 0, 0);
    deliver();
    state_show();
}

/* no notifications: kept, also for the next time. The lines come in as always */
static void mute_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    sx_setting_put("aichat", "notifications", muted() ? "on" : "off");
    own_save();
    state_show();
}

/* beside slynxedit: nobody of ours answers or writes any more, the AI servers go (as Stop all in slynxsys) */
static void stop_all_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char msg[700];
    int answer = persona_asked();
    C.n_called = 0;
    if (persona_at(CODE.worker))
        CODE.work = 0;
    if (answer) {
        STOPPED = 1;                    /* its end is no news */
        persona_stop(1);
    }
    if (!tools_stop_all(msg, sizeof msg) && answer)
        snprintf(msg, sizeof msg, _("Stopped: the answer"));
    room_note(C.room[0].id, msg);
    state_show();
}

static void clear_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    held_go();
    Room *r = &C.room[C.open];
    CODE.work = 0;                      /* its message goes, nothing left to click */
    room_clear(r);
    state_show();
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "pc", sx_json_new_string(link_here()));
    room_into(j, r);
    sx_json_set(j, "clear", sx_json_new_bool(1));
    link_send(j);
}

static void on_settings(SxApp *app, const char *prog, void *d)
{
    (void) app, (void) d;
    if (!strcmp(prog, "aichat") && OWN_SAVES) {
        OWN_SAVES--;                    /* Mute, a room: nothing else changed, the links stay up */
        return;
    }
    if (!strcmp(prog, "aichat") || !strcmp(prog, "ai")) {
        read_user();
        if (!CODE.key)
            link_reload();
        if (!CODE.key)
            droid_reload();
        deliver();                      /* "Wake only when called" may be off now */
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
    int tw, th;
    sx_widget_size(C.more, &bw, &bh);
    sx_widget_size(C.tabs, &tw, &th);
    int mw, mh, pw;
    sx_widget_size(C.machines, &mw, &mh);
    sx_widget_size(C.personas, &pw, &mh);
    int most = w->w - 2 * p - bw - mw - pw - 3 * gap;
    sx_widget_place(C.tabs, p, p, tw < most ? tw : most, th);
    sx_widget_place(C.more, p + (tw < most ? tw : most) + gap, p, bw, ch);
    sx_widget_place(C.machines, p + (tw < most ? tw : most) + bw + 2 * gap, p, mw, ch);
    sx_widget_place(C.personas, p + (tw < most ? tw : most) + bw + mw + 3 * gap, p, pw, ch);
    int top = p + th + gap;
    int py = CODE.key ? sx_pt(a, 6) / 2 : p;        /* beside slynxedit: in one line with its buttons (layout there) */
    if (CODE.key) {                     /* one room: Invite… instead */
        sx_widget_place(C.personas, p, py, pw, ch);
        top = py + ch + gap;
    }
    SxWidget *right[] = { C.clear, C.pause, C.mute, C.stop_all, C.show_hid };
    for (int i = 0; i < 5; i++) {
        if (!right[i]->visible)
            continue;
        sx_widget_size(right[i], &bw, &bh);
        x -= bw;
        sx_widget_place(right[i], x, top, bw, ch);
        x -= gap;
    }
    sx_widget_size(C.state, &bw, &bh);
    sx_widget_place(C.state, p, top + (ch - bh) / 2, x - p, bh);
    if (CODE.key) {                     /* beside Invite…: there is room for a name */
        int find = CODE.find->visible ? ch + gap : 0;
        sx_widget_place(CODE.find, w->w - p - ch, py, ch, ch);
        sx_widget_place(C.state, p + pw + gap, py + (ch - bh) / 2, w->w - 2 * p - pw - gap - find, bh);
    }
    int ih = input_height(), by = w->h - p - ih;
    sx_widget_size(C.send, &bw, &bh);
    sx_widget_place(C.send, w->w - p - bw, w->h - p - ch, bw, ch);
    if (CODE.key)                       /* a narrow column: the whole width, Send under it */
        by -= ch + gap;
    sx_widget_place(C.input, p, by, CODE.key ? w->w - 2 * p : w->w - 2 * p - bw - gap, ih);
    int tagx = p, rows = ADD.f.n > 0;     /* the dropped files, above the input line */
    for (int pass = 0; pass < 2; pass++) {
        int row = 0;
        tagx = p;
        for (int i = 0; i < ADD.f.n; i++) {
            sx_widget_size(ADD.tag[i], &bw, &bh);
            if (tagx > p && tagx + bw > w->w - p)
                tagx = p, row++;
            if (pass)
                sx_widget_place(ADD.tag[i], tagx, by + row * (ch + gap / 2), bw, ch);
            tagx += bw + gap / 2;
        }
        if (!pass && rows)
            by -= (row + 1) * (ch + gap / 2) + gap / 2;
    }
    sx_widget_place(C.grip, p, by - gap, w->w - 2 * p, gap);
    int y = top + ch + gap, tx = p;
    SxWidget *ticks[MAX_SESSIONS + MAX_FAR + PERSONAS_IN];
    int all = 0;
    for (int i = 0; i < C.ns; i++)
        if (C.s[i].tick->visible)
            ticks[all++] = C.s[i].tick;
    for (int i = 0; i < C.n_far; i++)
        if (C.far[i].tick->visible)
            ticks[all++] = C.far[i].tick;
    for (int i = 0; i < C.n_in; i++)
        if (C.in[i].tick->visible)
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
    for (int i = 0; i < C.n_rooms; i++)
        sx_widget_place(C.room[i].view, 0, y, w->w, by - gap - y);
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
            "       aichatsx --id ID ...          explicit session ID (default: $AICHATSX_ID, or terminal)\n"
            "In the chat beside slynxedit, KEY from the invitation: aichatsx --code KEY --wait, --say, --picture, --read, --leave and\n"
            "       aichatsx --code KEY --files              the files open in slynxedit\n"
            "       aichatsx --code KEY --get FILE           FILE as it stands in the editor\n"
            "       aichatsx --code KEY --proposal FILE      the proposed text for FILE, what the user hasn't dismissed\n"
            "       aichatsx --code KEY --suggest FILE NEW   propose the text in NEW for FILE\n");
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

/* a path as slynxedit knows it, also of a file that isn't there yet */
static int whole_path(const char *in, char *out)
{
    char dir[PATH_MAX], real[PATH_MAX];
    if (realpath(in, out))
        return 1;
    if (snprintf(dir, sizeof dir, "%s", in) >= (int) sizeof dir)
        return 0;
    char *sl = strrchr(dir, '/');
    const char *name = sl ? strrchr(in, '/') + 1 : in;
    if (sl)
        *sl = 0;
    return *name && realpath(sl ? *dir ? dir : "/" : ".", real) && snprintf(out, PATH_MAX, "%s/%s", real, name) < PATH_MAX;
}

/* --get: slynxedit's copy, printed */
static int client_get(const char *what, const char *id, const char *path)
{
    char *copy = NULL, buf[65536];
    int done = hub_ask(what, id, path, &copy);
    FILE *f = done == 1 && copy ? fopen(copy, "re") : NULL;
    if (!f)
        fprintf(stderr, "aichatsx: %s\n", done == -1 ? "no window is open" : copy && *copy ? copy : "no answer from the window");
    for (size_t k; f && (k = fread(buf, 1, sizeof buf, f));)
        fwrite(buf, 1, k, stdout);
    if (f)
        fclose(f);
    if (f && !strcmp(what, "proposal"))     /* only to be read; the ones of --get are kept (CODE.base) */
        unlink(copy);
    free(copy);
    return f ? 0 : 1;
}

static int END_PIPE[2];
static void end_asked(int sig)
{
    (void) sig;
    (void) !write(END_PIPE[1], "", 1);
}

static void end_now(SxApp *a, void *d)          /* slynxedit closes */
{
    (void) d;
    sx_unwatch(a, END_PIPE[0]);
    sx_window_close(C.win);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "aichatsx"))
        return 0;
    const char *id = NULL;
    unsigned long into = 0;
    if (argc >= 3 && !strcmp(argv[1], "--code")) {
        CODE.key = atoi(argv[2]);
        if (CODE.key <= 1)
            return usage(2);
        hub_code(CODE.key);
        argv += 2, argc -= 2;
        if (argc == 5 && !strcmp(argv[1], "--into") && !strcmp(argv[3], "--dir")) {
            into = strtoul(argv[2], NULL, 0);
            snprintf(CODE.dir, sizeof CODE.dir, "%s", argv[4]);
            argc = 1;
        } else if (argc == 1) {
            return usage(2);
        }
    }
    int ai = 1;
    if (argc >= 3 && !strcmp(argv[1], "--id")) {
        id = argv[2];
        ai = 3;
    }
    if (ai < argc) {
        char at[PATH_MAX], new[PATH_MAX], two[2 * PATH_MAX + 2];
        if (CODE.key && !strcmp(argv[ai], "--files") && ai + 1 == argc)
            return client("files", id, NULL);
        if (CODE.key && ai + 1 < argc && !strncmp(argv[ai + 1], "new:", 4))
            snprintf(at, sizeof at, "%.40s", argv[ai + 1]);     /* a document without a name yet (--files) */
        else
            *at = 0;
        if (CODE.key && (((!strcmp(argv[ai], "--get") || !strcmp(argv[ai], "--proposal")) && ai + 2 == argc) || (!strcmp(argv[ai], "--suggest") && ai + 3 == argc))) {
            if (!*at && !whole_path(argv[ai + 1], at)) {
                fprintf(stderr, "aichatsx: %s: %s\n", argv[ai + 1], strerror(errno));
                return 1;
            }
            if (ai + 2 == argc)
                return client_get(argv[ai] + 2, id, at);
            if (!realpath(argv[ai + 2], new)) {
                fprintf(stderr, "aichatsx: %s: %s\n", argv[ai + 2], strerror(errno));
                return 1;
            }
            snprintf(two, sizeof two, "%s\n%s", at, new);
            return client("suggest", id, two);
        }
        if (!strcmp(argv[ai], "--stream") && ai + 1 == argc)
            return link_stream();
        if (!strcmp(argv[ai], "--read") && ai + 1 == argc)
            return client("read", id, NULL);
        if (!strcmp(argv[ai], "--leave") && ai + 1 == argc)
            return client("leave", id, NULL);
        if (!strcmp(argv[ai], "--say") && ai + 2 == argc)
            return client("say", id, argv[ai + 1]);
        if (!strcmp(argv[ai], "--job") && ai + 2 == argc && !strcmp(argv[ai + 1], "-"))     /* AIcoveSX's (jobs.c) */
            return client("job", id, "-");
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
            if (r == 2) {
                puts("AIchatSX: this chat is closed, slynxedit has ended. Do not start --wait --code again.");
                return 0;
            }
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
    C.app->embed = (Window) into;
    read_user();
    C.win = sx_window_new(C.app, "AIchatSX", 465, 570, 270, 225, paint, NULL, NULL);
    if (!C.win)
        return 1;
    sx_window_main(C.win);
    if (into) {                         /* as big as its place from the start; later slynxedit says so */
        Window r;
        int x, y;
        unsigned w, h, b, depth;
        if (XGetGeometry(C.app->dpy, (Window) into, &r, &x, &y, &w, &h, &b, &depth) && w > 1 && h > 1)
            XMoveResizeWindow(C.app->dpy, C.win->win, 0, 0, w, h);
    }
    C.win->on_close = win_close;
    C.state = sx_label_new(C.win, "", SX_LABEL_DIM);
    C.show_hid = sx_button_new(C.win, _("Show hidden"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.show_hid, show_hidden_clicked, NULL);
    sx_widget_show(C.show_hid, 0);
    C.mute = sx_button_new(C.win, _("Mute"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.mute, mute_clicked, NULL);
    C.stop_all = sx_button_new(C.win, _("Stop all"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.stop_all, stop_all_clicked, NULL);
    sx_widget_tip(C.stop_all, _("Personas, the model & every helper marked for it"));
    sx_widget_show(C.stop_all, CODE.key != 0);
    C.pause = sx_button_new(C.win, _("Pause"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.pause, pause_clicked, NULL);
    C.clear = sx_button_new(C.win, _("Clear"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.clear, clear_clicked, NULL);
    room_add("", 0);
    if (!CODE.key)
        rooms_load();
    Persona *shipped;                   /* the ones slynx brings are there too when AIcoveSX was never opened */
    int n_shipped = personas_load(&shipped);
    personas_free(shipped, n_shipped);
    C.grip = sx_grip_new(C.win, 0);
    sx_grip_on_drag(C.grip, grip_drag, NULL);
    sx_grip_on_double(C.grip, grip_double, NULL);
    C.input = sx_textbox_new(C.win, "", 3);
    sx_textbox_wrap(C.input, 1);
    C.send = sx_button_new(C.win, _("Send"), SX_BUTTON_ACCENT);
    sx_widget_on_change(C.send, send_line, NULL);
    for (int i = 0; i < MOST_FILES; i++) {
        ADD.tag[i] = sx_button_new(C.win, "", SX_BUTTON_NORMAL);
        sx_widget_on_change(ADD.tag[i], tag_clicked, (void *) (intptr_t) i);
        sx_widget_show(ADD.tag[i], 0);
    }
    sx_window_take_drops(C.win, dropped, NULL);
    C.more = sx_button_new(C.win, "+", SX_BUTTON_NORMAL);
    sx_widget_on_change(C.more, more_clicked, NULL);
    C.machines = sx_button_new(C.win, _("Machines"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.machines, machines_clicked, NULL);
    C.personas = sx_button_new(C.win, CODE.key ? _("Invite…") : _("Personas"), CODE.key ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    sx_widget_on_change(C.personas, CODE.key ? invite_clicked : personas_clicked, NULL);
    if (CODE.key) {
        chat_on_action(C.room[0].view, work_clicked, NULL);
        CODE.find = sx_button_new(C.win, "", SX_BUTTON_NORMAL);
        sx_button_set_icon(CODE.find, "edit-find", _("Show the message"));
        sx_widget_on_change(CODE.find, work_find, NULL);
        sx_widget_show(CODE.find, 0);
        sx_widget_show(C.more, 0);
        sx_widget_show(C.machines, 0);
    }
    tabs_fill();
    C.win->on_key = on_key;
    C.win->layout = layout;
    C.app->on_settings = on_settings;
    state_show();
    sx_window_focus(C.win, C.input);
    if (!hub_listen(C.app, asked, session_waited, link_subscribe))
        fprintf(stderr, "aichatsx: no socket, sessions cannot write\n");
    look(C.app, NULL);
    if (CODE.key) {                     /* this machine only: no links, no phone */
        paint_code(CODE.key);
        if (pipe2(END_PIPE, O_CLOEXEC) == 0 && sx_watch(C.app, END_PIPE[0], end_now, NULL)) {
            signal(SIGTERM, end_asked);
            signal(SIGHUP, end_asked);
        }
        prctl(PR_SET_PDEATHSIG, SIGTERM);
    } else {
        link_start(C.app, state_show, far_got, far_joined);
        droid_start(C.app, C.self, phone_hello, phone_got);
    }
    paint_start(C.app, picture_there);
    paint_after(personas_talk);
    sx_main(C.app);
    while (CODE.n_base)
        base_drop(0);
    hub_gone();
    droid_stop();
    link_stop();
    paint_stop();
    sx_close(C.app);
    return 0;
}
