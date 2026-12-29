/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxlock: the screen locked. The desktop as it is (its colour or gradient and its wallpaper), a
 * line to write the password on in the middle of the main monitor, nothing else. The keyboard and the mouse belong to it until your password opens it.
 *
 *   the picture   the desktop slynx-wm painted, wallpaper and all (the root window's
 *                 _XROOTPMAP_ID); without one, the theme's desktop colour or gradient
 *   the password  checked by PAM as you (pam_unix asks its own helper, unix_chkpwd, for your
 *                 password): the service "slynxlock" if /etc/pam.d has it, else "xscreensaver"
 *                 or "xlock", which Slackware has for its screen lockers. In a helper process,
 *                 from the moment it locks: a fingerprint reader (fprintd in PAM) opens it with a
 *                 finger, what PAM says ("Place your finger …") shows under the line, and the
 *                 screen never freezes while PAM waits
 *   the grab      keyboard and pointer; when another program holds them (a menu open), tried
 *                 again until it lets go
 *
 *   the words     in lolcat : a wrong password, and Caps Lock on, which it checks four
 *                 times a second
 *   the keyboard  a dropdown under the line, the layout in use shown; its menu as in slynxsys →
 *                 Input: yours (Input, the bar's list) first, then your own in X's folder, then
 *                 X's, a layout with variants as a flyout (../slynxsys/xkb.c reads them all). A
 *                 pick runs setxkbmap -layout NAME, as Input and the bar do. It is only for the
 *                 password: the layout and variant in use are kept before the first pick, and the
 *                 right password runs setxkbmap with them again. Your settings are never written
 *   the eye       at the end of the line (slynx's view-reveal icon): shows what you typed, again
 *                 hides it; hidden again after every try and with Escape
 *   the keys      a keyboard button beside the eye, for a machine with no keys at hand (a tablet,
 *                 a convertible folded back): it opens slynxkbd's board at the bottom of the main
 *                 monitor, inside the lock's own window. Its keys type into the line as keys do
 *                 (no XTest, nothing outside the lock sees them), in the layout in use, its dead
 *                 keys through the locale's compose table. Closed: nothing of it runs
 *   a fortune     when the system has fortune (bsd-games, fortune-mod): one under the line, in the
 *                 middle third of the screen, a new one every time it locks; asked for after the
 *                 screen is locked, so locking never waits for it. No fortune: nothing. slynxsys →
 *                 slynxlock (SCerovec): from the collections ticked there, only fortunes with the
 *                 words given (fortune -i -m, one of them at random), or the MOTD instead, or nothing
 *
 *   the saver     slynxlock --saver (slynx-power, when the lock comes while the screensaver shows):
 *                 the screensaver goes on in a window over the lock (sx_saver_start, as slynxsys →
 *                 slynxsaver sets it) until a key or the mouse; that key only ends it, the password
 *                 line is there after it. The lock never waits for it: locked first, then it starts.
 *                 Without --saver or --no-saver it was locked by hand: the screensaver comes at once, if
 *                 it has a time for mains or battery, whichever it runs on, and the tick is set (slynxsys →
 *                 Power, saver-lock). The keys that locked, still held, and the mouse's first 2 seconds
 *                 don't end it. Otherwise slynx-power says when it is due (_SLYNX_LOCK_SAVER on the root
 *                 window, 1 or 0). Any program can send that: it only shows or ends the screensaver
 *
 *   sleep, off    both off as they come (slynxsys → slynxlock → Security; SCerovec): Sleep, and Restart and
 *                 Shut down, as icons at the bottom of the main monitor, without the password.
 *                 Sleep at once (the lock is there when it wakes); the other two ask first, with a
 *                 red button over them, gone after 6 seconds. logind does it, never asking for
 *                 another password here: somebody else logged in, or a program holding it back, and it
 *                 says so. No Log out, on purpose: slynx started on the console leaves you there,
 *                 logged in, so it would open the lock
 *
 * Started by slynx-power (idle, lid, before sleeping), slynxnav's "Lock screen", or by hand. */
#include "slynx.h"
#include "../kbd/board.h"
#include "../slynxsys/xkb.h"
#include "../power/power.h"
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static SxApp *A;
static SxWindow *W;
static SxWidget *FIELD, *SAY, *CAPS, *EYE;
static SxWidget *KEYS, *PAD;            /* the keyboard button beside the eye, and its board */
static SxWidget *KBD;                   /* the layouts' dropdown; NULL: X gave no layout at all */
static XkbLayout *LAYS;                 /* yours in X's folder, then X's (../slynxsys/xkb.c) */
static int N_LAYS;
static char KBD_SHOWN[256];             /* the layout the dropdown shows ("rs(yz)"); "" not yet */
static char KBD_TEXT[256];              /* and its words */
static int KEPT;                        /* the layout as it was, kept before the first pick here */
static char KEPT_LAYOUT[256], KEPT_VARIANT[256];
static int SHOWN;                       /* the eye open: what you typed is shown */
static OskBoard OB;                     /* the board's keys (set up when it first opens) */
static struct xkb_compose_state *COMPOSE;   /* its dead keys: the locale's compose table */
static int XKB_EV;                      /* XKB's event (the board open): a new layout, Caps Lock */
static int MX, MY, MW, MH;              /* the main monitor: the line, the fortune and the board on it */

static void mon_read(void)
{
    sx_main_monitor(A, &MX, &MY, &MW, &MH);
}
static char *FORTUNE;                   /* its lines, wrapped to the middle third; NULL: none */
static XftColor INK;                    /* the line's ink (contrast_ink): the fortune's too */
static Picture DESK;                    /* the desktop's picture, or None */
static int GRABBED;
static char USER[64];
enum { DO_SLEEP, DO_RESTART, DO_OFF, N_DO };
static SxWidget *DO[N_DO], *SURE;       /* without the password, if switched on; the question over them */
static int SURE_FOR = -1, SURE_TIMER;
static const char *service(void)
{
    static const char *const S[] = { "slynxlock", "xscreensaver", "xlock" };
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) {
        char p[64];
        snprintf(p, sizeof p, "/etc/pam.d/%s", S[i]);
        if (access(p, R_OK) == 0)
            return S[i];
    }
    return "login";
}

/* ---- the check: PAM in a helper process, so the screen never freezes while a module waits (a
 * fingerprint reader waits for a finger) and what PAM says can be shown under the line. It starts
 * as soon as the screen is locked and again after every try: with fprintd in PAM a finger alone
 * opens it; the password goes to PAM when PAM asks for it (typed earlier: kept until then). The
 * helper talks over two pipes. To us, a line each: "I text" (PAM informs: "Place your finger …"),
 * "E text" (an error), "P text" (PAM asks for the password). From us: the password and a newline.
 * Its exit status: 0 the right one. ---- */
static pid_t AUTH_PID;                  /* the helper; 0 none */
static int AUTH_IN = -1, AUTH_OUT = -1; /* from it, to it */
static int ASKED;                       /* it waits for the password */
static int SENT;                        /* a password went to this helper */
static int SAID;                        /* SAY shows what PAM said (cleared when it asks again) */
static char PENDING[512];               /* typed before PAM asked */
static char ABUF[1024];                 /* its lines, read so far */
static size_t ALEN;

/* in the helper: one line to slynxlock */
static int HELP_IN = -1, HELP_OUT = -1;

static void help_say(char kind, const char *text)
{
    char line[600];
    int n = snprintf(line, sizeof line - 1, "%c%s", kind, text ? text : "");
    if (n < 0)
        return;
    if (n > (int) sizeof line - 2)
        n = (int) sizeof line - 2;
    for (int i = 1; i < n; i++)         /* PAM's own line breaks: one line here */
        if (line[i] == '\n' || line[i] == '\r')
            line[i] = ' ';
    line[n++] = '\n';
    if (write(HELP_OUT, line, (size_t) n) < 0)
        _exit(1);
}

static int help_talk(int n, const struct pam_message **msg, struct pam_response **resp, void *data)
{
    (void) data;
    struct pam_response *r = calloc((size_t) n, sizeof *r);
    if (!r)
        return PAM_BUF_ERR;
    for (int i = 0; i < n; i++) {
        int st = msg[i]->msg_style;
        if (st == PAM_TEXT_INFO || st == PAM_ERROR_MSG) {
            help_say(st == PAM_TEXT_INFO ? 'I' : 'E', msg[i]->msg);
            continue;
        }
        if (st != PAM_PROMPT_ECHO_OFF && st != PAM_PROMPT_ECHO_ON)
            continue;
        help_say('P', msg[i]->msg);
        char pw[512], ch;
        size_t k = 0;
        ssize_t got;
        while ((got = read(HELP_IN, &ch, 1)) == 1 && ch != '\n')
            if (k < sizeof pw - 1)
                pw[k++] = ch;
        pw[k] = 0;
        if (got != 1) {                 /* slynxlock went away: no answer */
            explicit_bzero(pw, sizeof pw);
            for (int j = 0; j < i; j++)
                if (r[j].resp) {
                    explicit_bzero(r[j].resp, strlen(r[j].resp));
                    free(r[j].resp);
                }
            free(r);
            return PAM_CONV_ERR;
        }
        r[i].resp = strdup(pw);
        explicit_bzero(pw, sizeof pw);
    }
    *resp = r;
    return PAM_SUCCESS;
}

static void helper(int in, int out)     /* the helper's whole life; never returns */
{
    HELP_IN = in, HELP_OUT = out;
    signal(SIGPIPE, SIG_DFL);           /* slynxlock gone: so is the helper */
    struct pam_conv conv = { help_talk, NULL };
    pam_handle_t *h = NULL;
    int r = pam_start(service(), USER, &conv, &h);
    if (r == PAM_SUCCESS) {
        r = pam_authenticate(h, 0);
        if (r == PAM_SUCCESS)
            pam_setcred(h, PAM_REFRESH_CRED);
        pam_end(h, r);
    }
    _exit(r == PAM_SUCCESS ? 0 : 1);
}

/* in slynxlock */
static void kbd_back(void);

static void unlock(void)
{
    kbd_back();                         /* a layout picked here was only for the password */
    XDeleteProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False));
    XUngrabKeyboard(A->dpy, CurrentTime);
    XUngrabPointer(A->dpy, CurrentTime);
    /* on the server before we end: a property still there with our dead pid is "killed while
     * locked" to slynx-power, which locks again at once (the right password, locked again) */
    XSync(A->dpy, False);
    A->quit = 1;
}

static void send_pw(const char *pw)
{
    if (write(AUTH_OUT, pw, strlen(pw)) < 0 || write(AUTH_OUT, "\n", 1) < 0)
        return;                         /* the helper is gone: its end is on its way */
    ASKED = 0;
    SENT = 1;
    SAID = 0;
    sx_label_set(SAY, _("CHEKKIN…"));
}

static void auth_start(void);

static void auth_again(SxApp *a, void *data)
{
    (void) a; (void) data;
    auth_start();
}

static void auth_line(char kind, const char *text)
{
    if (kind == 'I' || kind == 'E') {
        if (*text) {
            sx_label_set(SAY, text);
            SAID = 1;
        }
    } else if (kind == 'P') {
        ASKED = 1;
        if (*PENDING) {
            send_pw(PENDING);
            explicit_bzero(PENDING, sizeof PENDING);
        } else if (SENT && *text) {     /* something more after the password (a phone code): what it wants */
            sx_label_set(SAY, text);
            SAID = 1;
        } else if (SAID) {              /* "Place your finger …" is over: the password now */
            sx_label_set(SAY, "");
            SAID = 0;
        }
    }
}

static void auth_done(void)
{
    sx_unwatch(A, AUTH_IN);
    close(AUTH_IN);
    close(AUTH_OUT);
    AUTH_IN = AUTH_OUT = -1;
    int st = 0;
    pid_t got;
    while ((got = waitpid(AUTH_PID, &st, 0)) < 0 && errno == EINTR)
        ;
    int known = got == AUTH_PID;        /* only its own clear yes opens: no status is no yes */
    AUTH_PID = 0;
    ALEN = 0;
    if (known && WIFEXITED(st) && WEXITSTATUS(st) == 0) {
        unlock();
        return;
    }
    int tried = SENT;
    if (tried) {
        sx_label_set(SAY, _("OH NOES, WRONG PASSWERD"));
        SAID = 0;
    }
    SENT = ASKED = 0;
    /* again in a moment: "wrong" stays readable (typing starts it at once, on_enter), and a
     * module that says no by itself (no try made) never makes a loop */
    sx_after(A, tried ? 1500 : 2000, auth_again, NULL);
}

static void auth_ready(SxApp *a, void *data)
{
    (void) a; (void) data;
    ssize_t got = read(AUTH_IN, ABUF + ALEN, sizeof ABUF - 1 - ALEN);
    if (got < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (got <= 0) {                     /* the helper ended */
        auth_done();
        return;
    }
    ALEN += (size_t) got;
    char *nl;
    while ((nl = memchr(ABUF, '\n', ALEN))) {
        *nl = 0;
        auth_line(ABUF[0], ABUF + 1);
        size_t used = (size_t) (nl - ABUF) + 1;
        memmove(ABUF, nl + 1, ALEN - used);
        ALEN -= used;
    }
    if (ALEN == sizeof ABUF - 1)        /* a line longer than that: dropped */
        ALEN = 0;
}

static void auth_start(void)
{
    if (AUTH_PID)
        return;
    int up[2], down[2];
    if (pipe(up))
        return;
    if (pipe(down)) {
        close(up[0]);
        close(up[1]);
        return;
    }
    for (int i = 0; i < 2; i++) {       /* not into what PAM runs (unix_chkpwd) */
        fcntl(up[i], F_SETFD, FD_CLOEXEC);
        fcntl(down[i], F_SETFD, FD_CLOEXEC);
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(up[0]);
        close(down[1]);
        helper(down[0], up[1]);
    }
    close(up[1]);
    close(down[0]);
    if (pid < 0) {
        close(up[0]);
        close(down[1]);
        sx_after(A, 2000, auth_again, NULL);
        return;
    }
    AUTH_PID = pid, AUTH_IN = up[0], AUTH_OUT = down[1];
    ALEN = 0, ASKED = SENT = 0;
    fcntl(AUTH_IN, F_SETFL, O_NONBLOCK);
    sx_watch(A, AUTH_IN, auth_ready, NULL);
}

static void on_enter(SxWidget *w, void *data)
{
    (void) data;
    char pw[512];
    snprintf(pw, sizeof pw, "%s", sx_entry_get(w));
    sx_entry_set(w, "");
    SHOWN = 0;                          /* after every try: hidden again */
    sx_entry_secret(FIELD, 1);
    sx_widget_redraw(EYE);
    if (!*pw)
        return;
    if (AUTH_PID && ASKED) {
        send_pw(pw);
    } else {                            /* PAM isn't asking yet (a finger awaited): for when it does */
        snprintf(PENDING, sizeof PENDING, "%s", pw);
        if (!AUTH_PID)
            auth_start();
    }
    explicit_bzero(pw, sizeof pw);
}

static int panel_height(void)
{
    return sx_control_height(A) + 2 * (sx_font_height(A->font_small) + sx_pt(A, 1.5)) + sx_pt(A, 49.5)
           + (KBD ? sx_control_height(A) + sx_pt(A, 7.5) : 0);
}

/* ---- the keyboard layouts. In use: X's _XKB_RULES_NAMES (rules, model, layouts, variants,
 * options, each ended by a 0), the layout of the group in use. A pick switches only until the
 * right password: kbd_keep before the first one, kbd_back in unlock ---- */
static int names_get(unsigned char **p, unsigned long *len, Atom *type)
{
    int fmt;
    unsigned long after;
    *p = NULL;
    *len = 0;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XKB_RULES_NAMES", False), 0, 1024, False,
                           AnyPropertyType, type, &fmt, len, &after, p) != Success || !*p || fmt != 8) {
        if (*p)
            XFree(*p);
        *p = NULL;
        return 0;
    }
    return 1;
}

static void names_field(const unsigned char *p, unsigned long len, int field, char *out, size_t n)
{
    const char *t = (const char *) p, *end = t + len;
    *out = 0;
    for (int f = 0; t < end; f++) {
        size_t l = strnlen(t, (size_t) (end - t));
        if (f == field) {
            snprintf(out, n, "%.*s", (int) l, t);
            return;
        }
        t += l + 1;
    }
}

/* the layout in use, as setxkbmap takes it: the group's layout, with its variant if X keeps that
 * apart ("us" + "intl": "us(intl)"); a pick here or in Input is one already ("rs(yz)") */
static void kbd_now(char *out, size_t n)
{
    unsigned char *p;
    unsigned long len;
    Atom type;
    char list[256], vars[256];
    *out = 0;
    if (!names_get(&p, &len, &type))
        return;
    names_field(p, len, 2, list, sizeof list);
    names_field(p, len, 3, vars, sizeof vars);
    XFree(p);
    XkbStateRec st;
    int g = XkbGetState(A->dpy, XkbUseCoreKbd, &st) == Success ? st.group : 0;
    const char *t = list, *v = vars;
    for (int i = 0; i < g; i++) {
        t = strchr(t, ',') ? strchr(t, ',') + 1 : t + strlen(t);
        v = strchr(v, ',') ? strchr(v, ',') + 1 : v + strlen(v);
    }
    int tl = (int) strcspn(t, ","), vl = (int) strcspn(v, ",");
    if (vl && !memchr(t, '(', (size_t) tl))
        snprintf(out, n, "%.*s(%.*s)", tl, t, vl, v);
    else
        snprintf(out, n, "%.*s", tl, t);
}

static int popup_open(void)                 /* the dropdown's menu (ours, not the lock's window) */
{
    for (int i = 0; i < A->n_windows; i++)
        if (A->windows[i] != W && (A->windows[i]->popup == SX_POPUP_LIST || A->windows[i]->popup == SX_POPUP_MENU))
            return 1;
    return 0;
}

/* a layout in words, as Input says it: "German", "Serbian (Cyrillic, ZE and ZHE swapped)", for
 * one of yours with a part "my_keyboard · game"; unknown: its name */
static void kbd_words(const char *code, char *out, size_t n)
{
    char name[48], var[48] = "";
    const char *o = strchr(code, '(');
    size_t cl = strlen(code);
    if (o && cl > 2 && code[cl - 1] == ')') {
        snprintf(name, sizeof name, "%.*s", (int) (o - code), code);
        snprintf(var, sizeof var, "%.*s", (int) (cl - (size_t) (o - code) - 2), o + 1);
    } else
        snprintf(name, sizeof name, "%s", code);
    const char *desc = NULL;
    int own = 0;
    for (int i = 0; i < N_LAYS && !desc; i++)
        if (!*LAYS[i].variant && !strcmp(LAYS[i].name, name)) {
            desc = LAYS[i].desc;
            own = LAYS[i].own;
        }
    snprintf(out, n, "%s", code);
    if (!desc)
        return;
    if (!*var) {
        snprintf(out, n, "%s", desc);
        return;
    }
    XkbVariant v[XKB_MAX_VARIANTS];
    int nv = xkb_variants(name, v, XKB_MAX_VARIANTS);
    for (int i = 1; i < nv; i++)
        if (!strcmp(v[i].name, var)) {
            if (!own)                       /* X's say the language already: "English (US, intl., …)" */
                snprintf(out, n, "%s", v[i].desc);
            else
                snprintf(out, n, "%s · %s", desc, v[i].desc);
            return;
        }
}

static void kbd_show(void)                  /* the one in use shown (when it changed), menu closed */
{
    if (!KBD || popup_open())
        return;
    char now[256];
    kbd_now(now, sizeof now);
    if (!*now || !strcmp(now, KBD_SHOWN))
        return;
    snprintf(KBD_SHOWN, sizeof KBD_SHOWN, "%s", now);
    kbd_words(now, KBD_TEXT, sizeof KBD_TEXT);
    const char *items[] = { KBD_TEXT };
    sx_dropdown_set_items(KBD, items, 1, 0);
}

/* the layout and variant in use: kept once, before the first pick */
static void kbd_keep(void)
{
    if (KEPT)
        return;
    unsigned char *p;
    unsigned long len;
    Atom type;
    if (!names_get(&p, &len, &type))
        return;
    names_field(p, len, 2, KEPT_LAYOUT, sizeof KEPT_LAYOUT);
    names_field(p, len, 3, KEPT_VARIANT, sizeof KEPT_VARIANT);
    XFree(p);
    KEPT = *KEPT_LAYOUT != 0;
}

/* the right password: setxkbmap with the kept layout and variant (-layout alone drops the variant) */
static void kbd_back(void)
{
    if (!KEPT)
        return;
    sx_run((char *const[]) { "setxkbmap", "-layout", KEPT_LAYOUT, "-variant", KEPT_VARIANT, NULL }, NULL, NULL,
           SX_RUN_QUIET, NULL);
    KEPT = 0;
}

/* a pick: setxkbmap -layout NAME, as Input and the bar */
#define PICKS 2000
static char PICK[PICKS][96];                /* the menu's codes, by the number its items carry */
static int N_PICK;

static long pick_add(const char *code)
{
    if (N_PICK >= PICKS)
        return -1;
    snprintf(PICK[N_PICK], sizeof PICK[0], "%s", code);
    return N_PICK++;
}

static void kbd_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    long k = (long) data;
    char now[256];
    kbd_now(now, sizeof now);
    if (k >= 0 && k < N_PICK && strcmp(PICK[k], now)) {
        kbd_keep();
        if (!KEPT || sx_run((char *const[]) { "setxkbmap", "-layout", PICK[k], NULL }, NULL, NULL, SX_RUN_QUIET,
                            NULL) != 0) {
            sx_label_set(SAY, _("CANT HAZ DAT KEYBORD"));
            SAID = 0;
        }
        kbd_show();                         /* what X has now, whatever happened */
    }
    sx_window_focus(W, FIELD);              /* the password goes on where it was */
}

/* one layout: an item, or (with variants) a flyout: the layout as it is first, then each variant */
static void menu_layout(SxMenu *m, const XkbLayout *l)
{
    XkbVariant v[XKB_MAX_VARIANTS];
    int nv = xkb_variants(l->name, v, XKB_MAX_VARIANTS);
    long as_is = pick_add(l->name);
    if (nv <= 1) {
        sx_menu_add(m, l->desc, kbd_pick, (void *) as_is);
        return;
    }
    SxMenu *sub = sx_menu_new(A);
    sx_menu_add(sub, l->desc, kbd_pick, (void *) as_is);
    sx_menu_add_separator(sub);
    for (int i = 1; i < nv; i++) {
        char code[96];
        snprintf(code, sizeof code, "%s(%s)", l->name, v[i].name);
        sx_menu_add(sub, v[i].desc, kbd_pick, (void *) pick_add(code));
    }
    sx_menu_add_sub(m, l->desc, sub);
}

/* the menu, made each time it opens: yours from Input ("layout = my_keyboard,rs(yz)"), then the
 * menu Input has (your own in X's folder, X's) */
static SxMenu *kbd_menu(SxWidget *w, void *data)
{
    (void) w; (void) data;
    N_PICK = 0;
    SxMenu *m = sx_menu_new(A);
    char path[1024], line[512], list[320] = "";
    sx_config_path("slynx/input", path, sizeof path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        char key[32], val[320];
        if (sscanf(line, " %31[^= ] = %319s", key, val) == 2 && !strcmp(key, "layout"))
            snprintf(list, sizeof list, "%s", val);
    }
    if (f)
        fclose(f);
    int yours = 0;
    for (char *ls = list; ls;) {
        char *lc = strchr(ls, ',');
        if (lc)
            *lc = 0;
        if (*ls) {
            char words[256];
            kbd_words(ls, words, sizeof words);
            sx_menu_add(m, words, kbd_pick, (void *) pick_add(ls));
            yours = 1;
        }
        ls = lc ? lc + 1 : NULL;
    }
    if (yours && N_LAYS)
        sx_menu_add_separator(m);
    int i = 0, own = 0;
    for (; i < N_LAYS && LAYS[i].own; i++)
        if (!*LAYS[i].variant && !LAYS[i].pending) {    /* a part of your file: in its flyout */
            menu_layout(m, &LAYS[i]);
            own = 1;
        }
    if (own && i < N_LAYS)
        sx_menu_add_separator(m);
    for (; i < N_LAYS; i++)
        if (!*LAYS[i].variant)
            menu_layout(m, &LAYS[i]);
    return m;
}

static void kbd_read(void)
{
    char now[256];
    kbd_now(now, sizeof now);
    if (!*now)                              /* X gave no layout at all: no dropdown */
        return;
    LAYS = malloc(XKB_MAX_LAYOUTS * sizeof *LAYS);
    N_LAYS = LAYS ? xkb_layouts(LAYS, XKB_MAX_LAYOUTS) : 0;
    const char *items[] = { "" };
    KBD = sx_dropdown_new(W, items, 1, 0);
    sx_dropdown_use_menu(KBD, kbd_menu, NULL);
    sx_widget_tip(KBD, _("Keyboard layout, until unlocked"));
    kbd_show();
}

/* a theme colour by name, the fallback if it has none */
static XRenderColor theme_rc(const char *name, const XftColor *fallback)
{
    const char *v = sx_theme_get(name);
    XftColor c;
    if (!v || !XftColorAllocName(A->dpy, A->visual, A->cmap, v, &c))
        c = *fallback;
    XRenderColor rc = c.color;
    rc.alpha = 0xffff;
    return rc;
}

/* the desktop's colour or gradient, as slynx-wm paints it, without its wallpaper picture */
static void desktop(SxCanvas *c, int w, int h)
{
    XRenderColor from = theme_rc("desktop", &A->theme.bg);
    const char *mode = sx_theme_get("desktop-mode");
    if (mode && !strcmp(mode, "gradient")) {
        XRenderColor to = theme_rc("desktop-to", &A->theme.sidebar);
        const char *mv = sx_theme_get("desktop-mirror");
        Picture grad = sx_gradient_new(A->dpy, w, h, sx_gradient_angle(sx_theme_get("desktop-direction")),
                                       mv && !strcmp(mv, "on"), from, to);
        XRenderComposite(A->dpy, PictOpSrc, grad, None, c->pic, 0, 0, 0, 0, 0, 0, (unsigned) w, (unsigned) h);
        XRenderFreePicture(A->dpy, grad);
    } else {
        XRenderFillRectangle(A->dpy, PictOpSrc, c->pic, &from, 0, 0, (unsigned) w, (unsigned) h);
    }
}

/* the ink for the line and the words under it: light or dark, whichever stands out from what is
 * painted behind them (the desktop there, measured) */
static void contrast_ink(SxCanvas *c, int x, int y, int w, int h)
{
    static XftColor ink;
    static int have = -1;
    XImage *im = XGetImage(A->dpy, c->pix, x, y, (unsigned) w, (unsigned) h, AllPlanes, ZPixmap);
    if (!im)
        return;
    Visual *v = A->visual;
    double sum = 0;
    int n = 0;
    for (int j = 0; j < h; j += 3)
        for (int i = 0; i < w; i += 3) {
            unsigned long p = XGetPixel(im, i, j);
            double r = (double) (p & v->red_mask) / v->red_mask, g = (double) (p & v->green_mask) / v->green_mask,
                   b = (double) (p & v->blue_mask) / v->blue_mask;
            sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
            n++;
        }
    XDestroyImage(im);
    int light = n && sum / n < 0.5;     /* dark behind: light ink */
    if (light == have)
        return;
    have = light;
    XRenderColor rc = light ? (XRenderColor) { 0xf2f2, 0xf2f2, 0xf2f2, 0xffff }
                            : (XRenderColor) { 0x1010, 0x1010, 0x1010, 0xffff };
    XftColorAllocValue(A->dpy, A->visual, A->cmap, &rc, &ink);
    INK = ink;
    sx_entry_line(FIELD, &ink);
    sx_label_color(SAY, &ink);
    sx_label_color(CAPS, &ink);
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    if (DESK)                           /* the desktop as it is, wallpaper and all */
        XRenderComposite(A->dpy, PictOpSrc, DESK, None, c->pic, 0, 0, 0, 0, 0, 0, (unsigned) w->w, (unsigned) w->h);
    else
        desktop(c, w->w, w->h);
    /* no box: the field is a line to write on, its ink standing out from what's behind it */
    int pw = sx_pt(A, 270), ph = panel_height();
    int px = MX + (MW - pw) / 2, py = MY + (MH - ph) / 2;
    contrast_ink(c, px, py, pw, ph);
    if (FORTUNE && !PAD->visible) {     /* a block in the middle third, under the line (not under the board) */
        int lh = sx_font_height(A->font), widest = 0, y = py + ph + sx_pt(A, 18);
        for (const char *l = FORTUNE; *l;) {
            int n = (int) strcspn(l, "\n"), tw = sx_text_width_n(A, A->font, l, n);
            if (tw > widest)
                widest = tw;
            l += n + (l[n] == '\n');
        }
        int x = MX + (MW - widest) / 2;
        for (const char *l = FORTUNE; *l; y += lh) {
            int n = (int) strcspn(l, "\n");
            sx_text_n(c, A->font, &INK, x, y, l, n);
            l += n + (l[n] == '\n');
        }
    }
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pw = sx_pt(A, 270), ph = panel_height(), pad = sx_pt(A, 15);
    (void) w;
    int px = MX + (MW - pw) / 2, py = MY + (MH - ph) / 2, ch = sx_control_height(A);
    int lh = sx_font_height(A->font_small) + sx_pt(A, 1.5);
    sx_widget_place(FIELD, px + pad, py + pad, pw - 2 * pad - 2 * ch, ch);
    sx_widget_place(EYE, px + pw - pad - 2 * ch, py + pad, ch, ch);
    sx_widget_place(KEYS, px + pw - pad - ch, py + pad, ch, ch);
    if (PAD->visible) {                     /* the board: along the bottom of the main monitor */
        int bh = sx_pt_fixed(A, osk_height(&OB, osk_row_pt(sx_setting_get("osk", "size"))));
        sx_widget_place(PAD, MX, MY + MH - bh, MW, bh);
        osk_layout(&OB, MW, bh);
    }
    int dw = sx_pt(A, 33), gap = sx_pt(A, 10.5), n = 0, up = MY + MH - sx_pt(A, 27) - dw, x;
    for (int i = 0; i < N_DO; i++)
        n += DO[i] != NULL;
    x = MX + (MW - n * dw - (n - 1) * gap) / 2;
    for (int i = 0; i < N_DO; i++)
        if (DO[i]) {
            sx_widget_place(DO[i], x, up, dw, dw);
            x += dw + gap;
        }
    if (SURE) {
        int sw, sh;
        sx_widget_size(SURE, &sw, &sh);
        sx_widget_place(SURE, MX + (MW - sw) / 2, up - ch - gap, sw, ch);
    }
    sx_widget_place(SAY, px + pad, py + pad + ch + sx_pt(A, 7.5), pw - 2 * pad, lh);
    sx_widget_place(CAPS, px + pad, py + pad + ch + sx_pt(A, 12) + lh, pw - 2 * pad, lh);
    if (KBD)                                /* the layouts, the line's width */
        sx_widget_place(KBD, px + pad, py + pad + ch + sx_pt(A, 19.5) + 2 * lh, pw - 2 * pad, ch);
}

/* keyboard and mouse to us, the mouse kept inside our window */
static int take(void)
{
    int k = XGrabKeyboard(A->dpy, W->win, True, GrabModeAsync, GrabModeAsync, CurrentTime);
    int p = XGrabPointer(A->dpy, W->win, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                         GrabModeAsync, GrabModeAsync, W->win, None, CurrentTime);
    return k == GrabSuccess && p == GrabSuccess;
}

static int WITH_SAVER, BY_HAND;         /* starts with the screensaver over it; locked by hand */
static void saver_on(void);

/* another program may hold them for a moment (a menu): tried again for 2 seconds. Still not ours:
 * no lock picture over a screen whose keys go elsewhere: slynxlock says so and ends (slynx-power
 * tries again). Locked: _SLYNX_LOCKED (our pid) on the root window, which slynx-power waits for
 * before the computer sleeps */
static void grab(SxApp *app, void *data)
{
    (void) app; (void) data;
    static int tries;
    GRABBED = take();
    if (!GRABBED) {
        XUngrabKeyboard(A->dpy, CurrentTime);       /* only one of the two: let go, or two of us hold one each */
        XUngrabPointer(A->dpy, CurrentTime);
        if (++tries >= 20) {
            fprintf(stderr, "slynxlock: another program holds the keyboard or the mouse: not locked\n");
            exit(3);
        }
        sx_after(A, 100, grab, NULL);
        return;
    }
    long pid = (long) getpid();
    XChangeProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &pid, 1);
    XFlush(A->dpy);
    sx_window_focus(W, FIELD);
    if (WITH_SAVER)                     /* locked first; the screensaver over it */
        saver_on();
}

/* held, every quarter second: the toolkit takes the pointer again when the window maps (without
 * keeping it inside), and whatever else happened, it is ours and kept in again within 250 ms. The
 * dropdown's list open: it has them (ours too); it gives them back to the lock when it closes */
/* ---- the screensaver over the lock (--saver) ---- */
static Window SAVER_W;
static pid_t SAVER_P;
static int SAVER_X, SAVER_Y;            /* the pointer when it began: a little shake isn't a move */
static struct timespec SAVER_T;         /* locked by hand: when it began (0: the mouse ends it from the start) */
static char HELD[32];                   /* …and the keys down then (Super+L): their repeats don't end it */

/* the hand that locked by a click is still moving: 2 seconds long the mouse ends nothing */
static int mouse_settles(void)
{
    if (!SAVER_T.tv_sec)
        return 0;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if ((now.tv_sec - SAVER_T.tv_sec) * 1000 + (now.tv_nsec - SAVER_T.tv_nsec) / 1000000 >= 2000)
        SAVER_T.tv_sec = 0;
    return SAVER_T.tv_sec != 0;
}

/* are keys from the beginning still down? One let go counts as new the next time */
static int keys_held(void)
{
    char now[32];
    int any = 0;
    XQueryKeymap(A->dpy, now);
    for (int i = 0; i < 32; i++)
        any |= HELD[i] &= now[i];
    return any;
}

static void saver_off(void)
{
    if (!SAVER_W)
        return;
    sx_saver_stop(SAVER_P);
    XDestroyWindow(A->dpy, SAVER_W);
    SAVER_W = 0;
    SAVER_P = 0;
    sx_window_redraw(W);
    XFlush(A->dpy);
}

static void sure_over(void);

/* what was typed is gone, and hidden again (Escape, the screensaver) */
static void line_clear(void)
{
    if (COMPOSE)
        xkb_compose_state_reset(COMPOSE);
    sx_entry_set(FIELD, "");
    sx_label_set(SAY, "");
    explicit_bzero(PENDING, sizeof PENDING);
    SAID = 0;
    SHOWN = 0;
    sx_entry_secret(FIELD, 1);
    sx_widget_redraw(EYE);
}

/* a menu that closes gives the mouse to the lock's window as a whole: at once taken again so that the
 * screensaver's window gets its own clicks (not only with the next keep) */
static void take_soon(SxApp *app, void *data)
{
    (void) app; (void) data;
    if (GRABBED && !popup_open())
        take();
}

/* over the whole lock window, in the screen's own visual (the lock's may be see-through) */
static void saver_on(void)
{
    Display *d = A->dpy;
    if (SAVER_W)
        return;
    for (int i = 0; i < A->n_windows; i++) {    /* the list of layouts lies over the lock's window, its flyout too */
        SxWindow *p = A->windows[i];
        if (p == W || (p->popup != SX_POPUP_LIST && p->popup != SX_POPUP_MENU) || p->closing)
            continue;
        if (p->on_outside)
            p->on_outside(p, p->data);          /* as a click beside it: the whole menu closes */
        else
            sx_window_close(p);
        sx_after(A, 0, take_soon, NULL);
    }
    sx_window_focus(W, FIELD);          /* after it the keys go to the password again */
    sure_over();
    int sw = W->w, sh = W->h;
    XSetWindowAttributes at = { .background_pixel = BlackPixel(d, A->screen), .border_pixel = 0,
                                .colormap = DefaultColormap(d, A->screen),
                                /* the mouse is its own (on_other): a click never reaches a button under it */
                                .event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask };
    SAVER_W = XCreateWindow(d, W->win, 0, 0, (unsigned) sw, (unsigned) sh, 0, DefaultDepth(d, A->screen), InputOutput,
                            DefaultVisual(d, A->screen), CWBackPixel | CWBorderPixel | CWColormap | CWEventMask, &at);
    XMapRaised(d, SAVER_W);
    Window r, c;
    int wx, wy;
    unsigned mask;
    XQueryPointer(d, A->root, &r, &c, &SAVER_X, &SAVER_Y, &wx, &wy, &mask);
    if (BY_HAND) {                      /* only this first time */
        BY_HAND = 0;
        clock_gettime(CLOCK_MONOTONIC, &SAVER_T);
        XQueryKeymap(d, HELD);
    }
    SAVER_P = sx_saver_start(A, SAVER_W);
    XFlush(d);
}

static void keep(SxApp *app, void *data)
{
    (void) data;
    if (GRABBED && !popup_open())
        take();
    if (SAVER_W) {                      /* the mouse moved or a button: the lock's own screen */
        Window r, c;
        int x, y, wx, wy;
        unsigned mask;
        keys_held();
        if (mouse_settles())
            XQueryPointer(app->dpy, app->root, &r, &c, &SAVER_X, &SAVER_Y, &wx, &wy, &mask);
        else if (XQueryPointer(app->dpy, app->root, &r, &c, &x, &y, &wx, &wy, &mask) &&
            (abs(x - SAVER_X) > 4 || abs(y - SAVER_Y) > 4) && !(mask & (Button1Mask | Button2Mask | Button3Mask)))
            saver_off();                /* (a button held: when it's let go, on_other) */
    }
    sx_after(app, 250, keep, NULL);
}

/* the lock's window ends only by the right password: not by a click outside it, not by a "please
 * close" (WM_DELETE_WINDOW) any program can send */
static void stay(SxWindow *w, void *data)
{
    (void) w; (void) data;
}

/* keys first come here: Escape would close a popup window like this one, so it only clears the
 * field. Nothing but the right password ends slynxlock. */
static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) state; (void) data;
    if (SAVER_W) {                      /* the screensaver showing: this key only ends it */
        if (!keys_held())
            saver_off();
        return 1;
    }
    if (ks == XK_Escape) {
        line_clear();
        return 1;
    }
    return 0;
}

/* Caps Lock on: it says so (a password typed in capitals is the usual wrong one) */
static void caps_check(SxApp *app, void *data)
{
    (void) data;
    XkbStateRec st;
    int on = XkbGetState(app->dpy, XkbUseCoreKbd, &st) == Success && (st.locked_mods & LockMask);
    static int was = -1;
    if (on != was) {
        sx_label_set(CAPS, on ? _("CAPS LOCK IZ ON. Y U SHOUT?") : "");
        was = on;
    }
    kbd_show();                             /* switched here, or by a key: shown as it is */
    sx_after(app, 250, caps_check, NULL);
}

/* stay on top of everything, even windows that come later; the screen grows (a monitor, RandR):
 * the window with it, so there is no "outside" to click */
static void on_other(SxApp *app, XEvent *ev, void *data)
{
    (void) app; (void) data;
    if (XKB_EV && ev->type == XKB_EV) {     /* another layout (the list, a key): the board's labels anew */
        XkbEvent *x = (XkbEvent *) ev;
        if (x->any.xkb_type == XkbMapNotify || x->any.xkb_type == XkbNewKeyboardNotify) {
            if (x->any.xkb_type == XkbMapNotify)
                XkbRefreshKeyboardMapping(&x->map);
            osk_keys_find(&OB);
        }
        if (x->any.xkb_type == XkbStateNotify) {
            OB.group = x->state.group;
            if (x->state.changed & XkbModifierLockMask)     /* the real Caps Lock: the board's too */
                OB.caps = !!(x->state.locked_mods & LockMask);
        }
        if (PAD->visible)
            sx_widget_redraw(PAD);
        return;
    }
    if (SAVER_W && ev->xany.window == SAVER_W) {    /* a click or a movement only ends the screensaver */
        if (mouse_settles())
            return;
        if (ev->type == ButtonRelease ||
            (ev->type == MotionNotify && (abs(ev->xmotion.x_root - SAVER_X) > 4 || abs(ev->xmotion.y_root - SAVER_Y) > 4)))
            saver_off();
        return;
    }
    if (ev->type == ClientMessage) {
        if (ev->xclient.message_type != XInternAtom(A->dpy, "_SLYNX_LOCK_SAVER", False) || ev->xclient.format != 32)
            return;
        if (!ev->xclient.data.l[0]) {
            saver_off();
        } else if (GRABBED && !SAVER_W) {
            line_clear();               /* half a password stays with nobody */
            saver_on();
        }
        return;
    }
    if (ev->type == ConfigureNotify && ev->xconfigure.window == A->root) {
        if (SAVER_W)
            XResizeWindow(A->dpy, SAVER_W, (unsigned) ev->xconfigure.width, (unsigned) ev->xconfigure.height);
        XMoveResizeWindow(A->dpy, W->win, 0, 0, (unsigned) ev->xconfigure.width, (unsigned) ev->xconfigure.height);
        mon_read();                         /* a monitor came or went: the line to the main one */
        sx_window_relayout(W);
        sx_window_redraw(W);
        return;
    }
    if (ev->type != MapNotify && ev->type != ConfigureNotify)
        return;
    Window which = ev->type == MapNotify ? ev->xmap.window : ev->xconfigure.window;
    for (int i = 0; i < A->n_windows; i++)  /* ours (raised here, the dropdown's list): nothing to do */
        if (A->windows[i]->win == which)
            return;
    XRaiseWindow(A->dpy, W->win);
    for (int i = 0; i < A->n_windows; i++)  /* the dropdown's list, if open, stays over it */
        if (A->windows[i] != W)
            XRaiseWindow(A->dpy, A->windows[i]->win);
}

/* the desktop slynx-wm painted: the root window's _XROOTPMAP_ID */
static void desk_picture(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XROOTPMAP_ID", False), 0, 1, False, XA_PIXMAP,
                           &type, &format, &n, &after, &data) == Success && data && n == 1) {
        Pixmap pix = *(Pixmap *) data;
        DESK = XRenderCreatePicture(A->dpy, pix, A->format, 0, NULL);
    }
    if (data)
        XFree(data);
}

/* ---- the eye: slynx's view-reveal icon at the end of the line; open (on the accent): shown ---- */
static void eye_paint(SxWidget *w, SxCanvas *c)
{
    static SxImage *icon;
    static int size;
    int s = w->h * 2 / 3;
    if (!icon || size != s) {
        icon = sx_icon_load_ours(A, "view-reveal", s);
        if (!icon)
            icon = sx_icon_load(A, "view-reveal", s);
        size = s;
    }
    if (SHOWN || w->hover) {
        XftColor bg;
        sx_color_mix(A, &A->theme.surface, &A->theme.accent, SHOWN ? 60 : 25, &bg);
        sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(A, A->theme.radius));
    }
    if (icon)
        sx_image_draw(c, icon, w->x + (w->w - s) / 2, w->y + (w->h - s) / 2, s, s);
}

static void eye_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    if (button != Button1)
        return;
    SHOWN = !SHOWN;
    sx_entry_secret(FIELD, !SHOWN);
    sx_widget_redraw(w);
    sx_window_focus(W, FIELD);          /* typing goes on in the field */
}

static void eye_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_control_height(w->win->app);
}

static const SxClass EYE_CLASS = { .name = "eye", .paint = eye_paint, .press = eye_press, .size = eye_size };

/* ---- the keys: slynxkbd's board in the lock's window, typing into the line ---- */
static const KeyDef LOCK_ROW4[] = {     /* the lock's bottom row: hide, space, AltGr, Esc */
    { NULL, KK_HIDE, 0, 1.5, "⌄" }, { "SPCE", KK_FIXED, 0, 9, "" }, { "RALT", KK_MOD, M_ALTGR, 2, "AltGr" },
    { "ESC", KK_FIXED, 0, 2.5, "Esc" }, { NULL, -1, 0, 0, NULL } };
static const KeyDef *const LOCK_ROWS[] = { OSK_ROW0, OSK_ROW1, OSK_ROW2, OSK_ROW3, LOCK_ROW4 };

static int lock_usable(const KeyDef *d)
{
    return !d->name || strcmp(d->name, "TAB");  /* Tab has nowhere to go: a gap */
}

/* ---- sleep, restart, shut down without the password, if it's switched on ---- */
static void sure_over(void)                 /* the question gone */
{
    if (SURE_TIMER)
        sx_after_cancel(A, SURE_TIMER);
    SURE_TIMER = 0;
    SURE_FOR = -1;
    if (SURE)
        sx_widget_show(SURE, 0);
}

static void sure_late(SxApp *a, void *data)
{
    (void) a; (void) data;
    SURE_TIMER = 0;
    sure_over();
    sx_window_redraw(W);
}

static void do_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    if (!code)
        return;
    fprintf(stderr, "slynxlock: logind: %s\n", out ? out : "");
    sx_label_set(SAY, _("NOPE. SOMEBODY ELSE IZ BUSY"));
    SAID = 0;
}

/* logind's Suspend, Reboot, PowerOff; boolean:false: it never asks for a password (a window nobody could
 * reach here), it says no */
static void do_now(int what)
{
    static const char *const METHOD[N_DO] = { "org.freedesktop.login1.Manager.Suspend", "org.freedesktop.login1.Manager.Reboot",
                                              "org.freedesktop.login1.Manager.PowerOff" };
    char *argv[] = { "dbus-send", "--system", "--print-reply", "--dest=org.freedesktop.login1", "/org/freedesktop/login1",
                     (char *) METHOD[what], "boolean:false", NULL };
    if (sx_run_async(A, argv, NULL, NULL, SX_RUN_STDERR, do_done, NULL) < 0)
        do_done(A, 1, NULL, NULL);
}

static void on_do(SxWidget *w, void *data)
{
    (void) w;
    int what = (int) (intptr_t) data;
    sure_over();
    if (what == DO_SLEEP) {
        do_now(what);
    } else {
        SURE_FOR = what;
        sx_button_set_text(SURE, what == DO_OFF ? _("SHUT DOWN? WHAT U DIDNT SAVE IZ GONE") : _("RESTART? WHAT U DIDNT SAVE IZ GONE"));
        sx_widget_show(SURE, 1);
        SURE_TIMER = sx_after(A, 6000, sure_late, NULL);
    }
    sx_window_relayout(W);
    sx_window_redraw(W);
    sx_window_focus(W, FIELD);              /* typing goes on in the field; Enter never means yes here */
}

static void on_sure(SxWidget *w, void *data)
{
    (void) w; (void) data;
    int what = SURE_FOR;
    sure_over();
    sx_window_redraw(W);
    sx_window_focus(W, FIELD);
    if (what > DO_SLEEP)
        do_now(what);
}

static void do_buttons(void)
{
    static const char *const ICON[N_DO] = { "system-suspend", "system-reboot", "system-shutdown" };
    static const char *const TIP[N_DO] = { N_("Sleep"), N_("Restart"), N_("Shut down") };
    int on[N_DO];
    on[DO_SLEEP] = sx_setting_bool("lock", "sleep", 0);
    on[DO_RESTART] = on[DO_OFF] = sx_setting_bool("lock", "shutdown", 0);
    for (int i = 0; i < N_DO; i++) {
        if (!on[i])
            continue;
        DO[i] = sx_button_new(W, _(TIP[i]), SX_BUTTON_NORMAL);
        sx_button_set_icon(DO[i], ICON[i], TIP[i]);
        DO[i]->focusable = 0;               /* the mouse only: Tab and a key held down never get there */
        sx_widget_on_change(DO[i], on_do, (void *) (intptr_t) i);
    }
    if (DO[DO_OFF]) {
        SURE = sx_button_new(W, "", SX_BUTTON_DANGER);
        SURE->focusable = 0;
        sx_widget_on_change(SURE, on_sure, NULL);
        sx_widget_show(SURE, 0);
    }
}

static void keys_open(int on)
{
    if (on && !OB.a) {                      /* the first time: the board, X's keys, the compose table */
        osk_init(&OB, A, LOCK_ROWS, 5, lock_usable);
        osk_keys_find(&OB);
        osk_state_read(&OB);
        struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        const char *loc = setlocale(LC_CTYPE, NULL);
        struct xkb_compose_table *t = ctx ? xkb_compose_table_new_from_locale(ctx, loc ? loc : "C",
                                                                              XKB_COMPOSE_COMPILE_NO_FLAGS) : NULL;
        if (!t && ctx)
            t = xkb_compose_table_new_from_locale(ctx, "C", XKB_COMPOSE_COMPILE_NO_FLAGS);
        COMPOSE = t ? xkb_compose_state_new(t, XKB_COMPOSE_STATE_NO_FLAGS) : NULL;
        xkb_compose_table_unref(t);
        xkb_context_unref(ctx);
        int op, er, maj = XkbMajorVersion, min = XkbMinorVersion;
        if (XkbQueryExtension(A->dpy, &op, &XKB_EV, &er, &maj, &min))
            XkbSelectEvents(A->dpy, XkbUseCoreKbd, XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask,
                            XkbStateNotifyMask | XkbMapNotifyMask | XkbNewKeyboardNotifyMask);
        else
            XKB_EV = 0;
    }
    sx_widget_show(PAD, on);
    for (int i = 0; i < N_DO; i++)          /* the board lies where they are */
        if (DO[i])
            sx_widget_show(DO[i], !on);
    sure_over();
    sx_window_relayout(W);
    sx_window_redraw(W);
    sx_window_focus(W, FIELD);
}

static void keys_paint(SxWidget *w, SxCanvas *c)
{
    static SxImage *icon;
    static int size;
    int s = w->h * 2 / 3;
    if (!icon || size != s) {
        icon = sx_icon_load_ours(A, "slynxbar-keyboard", s);
        if (!icon)
            icon = sx_icon_load(A, "input-keyboard", s);
        size = s;
    }
    if (PAD->visible || w->hover) {
        XftColor bg;
        sx_color_mix(A, &A->theme.surface, &A->theme.accent, PAD->visible ? 60 : 25, &bg);
        sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(A, A->theme.radius));
    }
    if (icon)
        sx_image_draw(c, icon, w->x + (w->w - s) / 2, w->y + (w->h - s) / 2, s, s);
}

static void keys_press(SxWidget *w, int x, int y, int button)
{
    (void) w; (void) x; (void) y;
    if (button == Button1)
        keys_open(!PAD->visible);
}

static const SxClass KEYS_CLASS = { .name = "keys", .paint = keys_paint, .press = keys_press,
                                    .size = eye_size };

/* a key to the line, as a real one comes (the field's own key handler: Enter tries it) */
static void to_field(KeySym ks, const char *text)
{
    FIELD->cls->key(FIELD, ks, text, 0);
    sx_widget_redraw(FIELD);
}

/* what a letter key types: through the compose table (a dead key waits for the next one) */
static void type_char(KeySym ks)
{
    char text[64] = "";
    if (COMPOSE && xkb_compose_state_feed(COMPOSE, (xkb_keysym_t) ks) == XKB_COMPOSE_FEED_ACCEPTED) {
        switch (xkb_compose_state_get_status(COMPOSE)) {
        case XKB_COMPOSE_COMPOSING:
            return;                         /* a dead key: the next one gets its accent */
        case XKB_COMPOSE_CANCELLED:
            xkb_compose_state_reset(COMPOSE);
            return;                         /* no such pair: nothing, as with a real keyboard */
        case XKB_COMPOSE_COMPOSED:
            xkb_compose_state_get_utf8(COMPOSE, text, sizeof text);
            ks = xkb_compose_state_get_one_sym(COMPOSE);
            xkb_compose_state_reset(COMPOSE);
            to_field(ks, text);
            return;
        case XKB_COMPOSE_NOTHING:
            break;
        }
    }
    if (xkb_keysym_to_utf8((xkb_keysym_t) ks, text, sizeof text) > 1)
        to_field(ks, text);
}

static void pad_paint(SxWidget *w, SxCanvas *c)
{
    osk_paint(&OB, c, w->x, w->y, w->w, w->h);
}

static void pad_press(SxWidget *w, int x, int y, int button)
{
    (void) button;                          /* a long-press (touch: the right button) is a press too */
    int i = osk_key_at(&OB, x, y);
    if (i < 0)
        return;
    const KeyDef *d = OB.key[i].d;
    if (d->kind == KK_HIDE) {
        keys_open(0);
        return;
    }
    if (d->kind == KK_MOD) {                /* off → for the next key → locked → off */
        OB.mods[d->mod] = (OB.mods[d->mod] + 1) % 3;
        sx_widget_redraw(w);
        return;
    }
    OB.down = i;
    if (d->kind == KK_CHAR) {
        KeySym ks = osk_keysym(&OB, &OB.key[i]);
        if (ks != NoSymbol)
            type_char(ks);
    } else if (!strcmp(d->name, "SPCE")) {
        type_char(XK_space);
    } else if (!strcmp(d->name, "CAPS")) {
        OB.caps = !OB.caps;                 /* the board's own: X's Caps Lock stays as it is */
    } else {
        if (COMPOSE)
            xkb_compose_state_reset(COMPOSE);
        if (!strcmp(d->name, "BKSP"))
            to_field(XK_BackSpace, "");
        else if (!strcmp(d->name, "RTRN"))
            to_field(XK_Return, "");
        else if (!strcmp(d->name, "ESC"))
            on_key(W, XK_Escape, 0, NULL);
    }
    for (int m = 0; m < N_MODS; m++)        /* the ones for one key are used */
        if (OB.mods[m] == 1)
            OB.mods[m] = 0;
    sx_widget_redraw(w);
    sx_window_focus(W, FIELD);
}

static void pad_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    OB.down = -1;
    sx_widget_redraw(w);
}

static const SxClass PAD_CLASS = { .name = "osk", .paint = pad_paint, .press = pad_press, .release = pad_release };

/* ---- a fortune: its text with tabs as spaces, lines too long for the middle third wrapped at a
 * space; 1 if it fits under the line ---- */
static int fortune_take(const char *out)
{
    int third = MW / 3;
    size_t cap = strlen(out) * 18 + 2, k = 0;         /* a tab: 8 spaces; each could end a line */
    char *t = malloc(cap);
    if (!t)
        return 0;
    int lines = 0;
    for (const char *l = out; *l;) {
        int n = (int) strcspn(l, "\n");
        char line[1024];
        int m = 0;
        for (int i = 0; i < n && m < (int) sizeof line - 9; i++) {    /* tabs: to the next eighth column */
            if (l[i] == '\t')
                do
                    line[m++] = ' ';
                while (m % 8);
            else if (l[i] != '\r')
                line[m++] = l[i];
        }
        line[m] = 0;
        const char *p = line;
        if (!*p) {                      /* an empty line (before the "-- author"): just the break */
            t[k++] = '\n';
            lines++;
        }
        while (*p) {                    /* as much as fits; at a space when there is one */
            int fit = (int) strlen(p);
            while (fit > 0 && sx_text_width_n(A, A->font, p, fit) > third) {
                int sp = fit - 1;
                while (sp > 0 && p[sp] != ' ')
                    sp--;
                fit = sp > 0 ? sp : fit - 1;
            }
            if (fit <= 0)
                fit = 1;
            memcpy(t + k, p, (size_t) fit);
            k += (size_t) fit;
            t[k++] = '\n';
            lines++;
            p += fit;
            while (*p == ' ')
                p++;
        }
        l += n + (l[n] == '\n');
    }
    while (k && t[k - 1] == '\n')
        k--, lines--;
    t[k] = 0;
    lines++;
    int ph = panel_height();
    int room = MH - ((MH - ph) / 2 + ph + sx_pt(A, 18)) - sx_pt(A, 18);
    if (!k || lines * sx_font_height(A->font) > room) {
        free(t);
        return 0;
    }
    free(FORTUNE);
    FORTUNE = t;
    return 1;
}

/* a fortune (lib/fortune.c, from slynxsys → slynxlock's settings), taken when it fits under the line */
static int lock_take(const char *text, void *data)
{
    (void) data;
    if (!fortune_take(text))
        return 0;
    sx_window_redraw(W);
    return 1;
}

/* asked in the background, so locking never waits for it; switched off: not even run */
static void fortune_ask(void)
{
    if (sx_setting_bool("lock", "fortune", 1))
        sx_fortune_ask(A, lock_take, NULL);
}

/* _SLYNX_LOCKED: a slynxlock that runs has keyboard and mouse */
static int locked_already(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long pid = 0;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_SLYNX_LOCKED", False), 0, 1, False, XA_CARDINAL,
                           &type, &format, &n, &after, &data) == Success && data && n == 1 && format == 32)
        pid = *(long *) data;
    if (data)
        XFree(data);
    if (pid <= 0)
        return 0;
    char p[64], comm[32] = "";
    snprintf(p, sizeof p, "/proc/%ld/comm", pid);       /* by name too: a dead one's number may be another program's */
    FILE *f = fopen(p, "re");
    if (f && !fgets(comm, sizeof comm, f))
        *comm = 0;
    if (f)
        fclose(f);
    return !strcmp(comm, "slynxlock\n");
}

/* one per screen: Super+L held down starts us again with every repeat, and several of us take the keyboard and the
 * mouse from each other until nobody locks. A selection says who's first; the server drops it when that one ends.
 * Any program can have it, so it alone proves nothing: 0 only once the screen is locked. Not locked after 2.5 seconds
 * (grab gives up after 2): we take it over and lock. A new owner gets its own 2.5 seconds, three times at most */
static int first_one(void)
{
    Display *d = A->dpy;
    Atom sel = XInternAtom(d, "_SLYNX_LOCK_ONE", False);
    Window w = XCreateSimpleWindow(d, A->root, -1, -1, 1, 1, 0, 0, 0), was = None;
    for (int t = 0, news = 0;; t += 50) {
        XGrabServer(d);
        Window owner = XGetSelectionOwner(d, sel);
        if (owner != was && news++ < 3)
            was = owner, t = 0;
        int ours = owner == None || t >= 2500;
        if (ours)
            XSetSelectionOwner(d, sel, w, CurrentTime);
        XUngrabServer(d);
        XSync(d, False);
        if (ours && owner != None)
            fprintf(stderr, "slynxlock: another program says it is the lock, but the screen isn't locked: locking\n");
        if (ours)
            return 1;
        if (locked_already())
            return 0;
        usleep(50000);
    }
}

/* locked by hand: the screensaver at once? Its time says that there is one, for mains or battery apart */
static int saver_at_once(void)
{
    PowerConf c;
    Battery b;
    power_conf_load(&c);
    int where = battery_read(&b) && !b.plugged && !b.unsure ? PW_BAT : PW_AC;
    return c.saver[where] && c.saver_lock[where];
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxlock"))
        return 0;
    WITH_SAVER = argc > 1 && !strcmp(argv[1], "--saver");
    BY_HAND = argc < 2 && saver_at_once();
    WITH_SAVER |= BY_HAND;
    srand((unsigned) time(NULL) ^ (unsigned) getpid());    /* each lock its own pick of the fortunes found */
    struct passwd *pw = getpwuid(getuid());
    if (!pw) {
        fprintf(stderr, "slynxlock: who are you?\n");
        return 1;
    }
    snprintf(USER, sizeof USER, "%s", pw->pw_name);
    A = sx_open();
    if (!A) {
        fprintf(stderr, "slynxlock: no X display\n");
        return 1;
    }
    if (!first_one())
        return 0;
    desk_picture();
    mon_read();
    int sw = DisplayWidth(A->dpy, DefaultScreen(A->dpy)), sh = DisplayHeight(A->dpy, DefaultScreen(A->dpy));
    W = sx_popup_new(A, 0, 0, sw, sh, paint, NULL, NULL);
    FIELD = sx_entry_new(W, "", _("PASSWERD PLZ"));
    sx_entry_no_caps(FIELD);            /* our own words for Caps Lock (caps_check) */
    sx_entry_secret(FIELD, 1);
    sx_entry_sealed(FIELD, 1);          /* anybody can stand here: with the eye open a paste would show the clipboard */
    sx_widget_on_change(FIELD, on_enter, NULL);
    EYE = calloc(1, sizeof *EYE);
    EYE->cls = &EYE_CLASS;
    EYE->visible = 1;
    sx_widget_tip(EYE, _("Show the password"));
    sx_window_add(W, EYE);
    KEYS = calloc(1, sizeof *KEYS);
    KEYS->cls = &KEYS_CLASS;
    KEYS->visible = 1;
    sx_widget_tip(KEYS, _("On-screen keyboard"));
    sx_window_add(W, KEYS);
    PAD = calloc(1, sizeof *PAD);
    PAD->cls = &PAD_CLASS;
    PAD->visible = 0;
    sx_window_add(W, PAD);
    SAY = sx_label_new(W, "", SX_LABEL_DIM);
    CAPS = sx_label_new(W, "", SX_LABEL_NORMAL);
    kbd_read();
    do_buttons();
    W->layout = layout;
    W->on_key = on_key;
    W->on_outside = stay;
    W->on_close = stay;
    sx_window_relayout(W);
    XSelectInput(A->dpy, A->root, SubstructureNotifyMask | StructureNotifyMask);
    A->on_other = on_other;
    XMapRaised(A->dpy, W->win);
    XSync(A->dpy, False);
    grab(A, NULL);
    sx_after(A, 250, keep, NULL);
    caps_check(A, NULL);
    signal(SIGPIPE, SIG_IGN);           /* a helper that ended never takes the lock screen with it */
    auth_start();                       /* PAM from now: a finger may open it before anything is typed */
    fortune_ask();                      /* locked first; the fortune comes when it comes */
    sx_main(A);
    return 0;
}
