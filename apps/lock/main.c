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
 *   the keyboard  a dropdown under the line, the layout in use shown: yours (slynxsys → Input, the
 *                 bar's list) first, your own files (~/.config/xkb), then every layout X knows. One
 *                 picked here is only for the password: before the first switch the keyboard as it
 *                 is gets kept (xkbcomp's .xkm, its _XKB_RULES_NAMES, the group), and the right
 *                 password puts exactly that back. Your settings are never written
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
 * Started by slynx-power (idle, lid, before sleeping), slynxnav's "Lock screen", or by hand. */
#include "slynx.h"
#include "../kbd/board.h"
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
typedef struct {
    char code[48];                      /* what setxkbmap takes */
    char text[128];                     /* what the list shows */
} Kbd;
static Kbd *KB;
static int N_KB, KB_CAP, KBD_SHOWN = -2;
static char KEPT[300];                  /* the keyboard as it was, once one was picked here; "" none */
static unsigned char *KEPT_NAMES;       /* its _XKB_RULES_NAMES, as it was */
static unsigned long KEPT_LEN;
static Atom KEPT_TYPE;
static int KEPT_GROUP;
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
    while (waitpid(AUTH_PID, &st, 0) < 0 && errno == EINTR)
        ;
    AUTH_PID = 0;
    ALEN = 0;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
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
    return sx_control_height(A) + 2 * (sx_font_height(A->font_small) + 2) + sx_px(A, 66)
           + (KBD ? sx_control_height(A) + sx_px(A, 10) : 0);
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

static void kbd_now(char *out, size_t n)
{
    unsigned char *p;
    unsigned long len;
    Atom type;
    char list[256];
    *out = 0;
    if (!names_get(&p, &len, &type))
        return;
    names_field(p, len, 2, list, sizeof list);
    XFree(p);
    XkbStateRec st;
    int g = XkbGetState(A->dpy, XkbUseCoreKbd, &st) == Success ? st.group : 0;
    const char *t = list;
    for (int i = 0; i < g && strchr(t, ','); i++)
        t = strchr(t, ',') + 1;
    snprintf(out, n, "%.*s", (int) strcspn(t, ","), t);
}

static int popup_open(void)                 /* the dropdown's list (ours, not the lock's window) */
{
    for (int i = 0; i < A->n_windows; i++)
        if (A->windows[i] != W && (A->windows[i]->popup == SX_POPUP_LIST || A->windows[i]->popup == SX_POPUP_MENU))
            return 1;
    return 0;
}

static void kbd_show(void)                  /* the one in use shown (when it changed), list closed */
{
    if (!KBD || popup_open())
        return;
    char now[256];
    kbd_now(now, sizeof now);
    int k = -1;
    for (int i = 0; i < N_KB; i++)
        if (!strcmp(KB[i].code, now))
            k = i;
    if (k < 0 || k == KBD_SHOWN)
        return;
    KBD_SHOWN = k;
    sx_dropdown_set(KBD, k);
}

/* the keyboard as it is now: kept once, before the first switch */
static int kbd_keep(void)
{
    if (*KEPT)
        return 1;
    const char *rd = getenv("XDG_RUNTIME_DIR");
    char dir[256], file[300];
    snprintf(dir, sizeof dir, "%s/slynxlock-XXXXXX", rd && *rd ? rd : "/tmp");
    if (!mkdtemp(dir))
        return 0;
    snprintf(file, sizeof file, "%s/kept.xkm", dir);
    if (sx_run((char *const[]) { "xkbcomp", "-w", "0", "-xkm", DisplayString(A->dpy), file, NULL }, NULL, NULL,
               SX_RUN_QUIET, NULL) != 0 || access(file, R_OK) != 0) {
        unlink(file);
        rmdir(dir);
        return 0;
    }
    snprintf(KEPT, sizeof KEPT, "%s", file);
    unsigned char *p;
    if (names_get(&p, &KEPT_LEN, &KEPT_TYPE)) {
        KEPT_NAMES = malloc(KEPT_LEN ? KEPT_LEN : 1);
        if (KEPT_NAMES)
            memcpy(KEPT_NAMES, p, KEPT_LEN);
        XFree(p);
    }
    XkbStateRec st;
    KEPT_GROUP = XkbGetState(A->dpy, XkbUseCoreKbd, &st) == Success ? st.group : 0;
    return 1;
}

/* the right password: the keyboard exactly as it was before the first switch here */
static void kbd_back(void)
{
    if (!*KEPT)
        return;
    sx_run((char *const[]) { "xkbcomp", "-w", "0", KEPT, DisplayString(A->dpy), NULL }, NULL, NULL, SX_RUN_QUIET, NULL);
    if (KEPT_NAMES)
        XChangeProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XKB_RULES_NAMES", False), KEPT_TYPE, 8,
                        PropModeReplace, KEPT_NAMES, (int) KEPT_LEN);
    XkbLockGroup(A->dpy, XkbUseCoreKbd, (unsigned) KEPT_GROUP);
    XSync(A->dpy, False);
    unlink(KEPT);
    *strrchr(KEPT, '/') = 0;
    rmdir(KEPT);
    *KEPT = 0;
}

/* one layout, by its name: X's own or a file in ~/.config/xkb/symbols (setxkbmap -I … -print |
 * xkbcomp, as setxkbmap alone finds only X's); its name then in _XKB_RULES_NAMES, as setxkbmap
 * writes it, so the bar and this dropdown show it */
static int kbd_put(const char *code)
{
    char dir[1024], inc[1100];
    struct stat sb;
    sx_config_path("xkb", dir, sizeof dir);
    int own = stat(dir, &sb) == 0 && S_ISDIR(sb.st_mode);
    snprintf(inc, sizeof inc, "-I%s", dir);
    char *map = NULL;
    char *print[] = { "setxkbmap", own ? inc : "-layout", own ? "-layout" : (char *) code,
                      own ? (char *) code : "-print", own ? "-print" : NULL, NULL };
    if (sx_run(print, NULL, NULL, SX_RUN_QUIET, &map) != 0 || !map || !*map) {
        free(map);
        return 0;
    }
    char *load[] = { "xkbcomp", "-w", "0", own ? inc : "-", own ? "-" : DisplayString(A->dpy),
                     own ? DisplayString(A->dpy) : NULL, NULL };
    int r = sx_run(load, map, NULL, SX_RUN_QUIET, NULL);
    free(map);
    if (r != 0)
        return 0;
    unsigned char *p;
    unsigned long len;
    Atom type;
    char f[5][256] = { "evdev", "pc105", "", "", "" };
    if (names_get(&p, &len, &type)) {
        for (int i = 0; i < 5; i++)
            names_field(p, len, i, f[i], sizeof f[i]);
        XFree(p);
    }
    snprintf(f[2], sizeof f[2], "%s", code);
    f[3][0] = 0;
    char all[1300];
    int n = 0;
    for (int i = 0; i < 5; i++)
        n += snprintf(all + n, sizeof all - (size_t) n, "%s", f[i]) + 1;
    XChangeProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XKB_RULES_NAMES", False), XA_STRING, 8,
                    PropModeReplace, (unsigned char *) all, n);
    XkbLockGroup(A->dpy, XkbUseCoreKbd, 0);
    XSync(A->dpy, False);
    return 1;
}

static void kbd_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_dropdown_get(w);
    char now[256];
    kbd_now(now, sizeof now);
    if (i >= 0 && i < N_KB && strcmp(KB[i].code, now)) {
        if (!kbd_keep() || !kbd_put(KB[i].code)) {
            sx_label_set(SAY, _("CANT HAZ DAT KEYBORD"));
            SAID = 0;
        }
        KBD_SHOWN = -2;
        kbd_show();                         /* what X has now, whatever happened */
    }
    sx_window_focus(W, FIELD);              /* the password goes on where it was */
}

static void kb_add(const char *code, const char *text)
{
    for (int i = 0; i < N_KB; i++)
        if (!strcmp(KB[i].code, code))
            return;
    if (N_KB == KB_CAP) {
        int cap = KB_CAP ? 2 * KB_CAP : 64;
        Kbd *m = realloc(KB, (size_t) cap * sizeof *KB);
        if (!m)
            return;
        KB = m;
        KB_CAP = cap;
    }
    snprintf(KB[N_KB].code, sizeof KB[0].code, "%s", code);
    snprintf(KB[N_KB].text, sizeof KB[0].text, "%s", text);
    N_KB++;
}

static int by_text(const void *a, const void *b)
{
    return strcasecmp(((const Kbd *) a)->text, ((const Kbd *) b)->text);
}

/* X's layouts: evdev.lst's "! layout", "  name   description", by their description */
static int x_layouts(Kbd **out)
{
    *out = NULL;
    FILE *f = fopen("/usr/share/X11/xkb/rules/evdev.lst", "r");
    if (!f)
        return 0;
    Kbd *k = NULL;
    int n = 0, cap = 0, in = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '!') {
            char sec[32] = "";
            sscanf(line, "! %31s", sec);
            in = !strcmp(sec, "layout");
            continue;
        }
        char code[48];
        int used = 0;
        if (!in || sscanf(line, " %47s %n", code, &used) != 1)
            continue;
        if (n == cap) {
            Kbd *m = realloc(k, (size_t) (cap = cap ? 2 * cap : 128) * sizeof *k);
            if (!m)
                break;
            k = m;
        }
        char *d = line + used, file[300];
        d[strcspn(d, "\n")] = 0;
        snprintf(file, sizeof file, "/usr/share/X11/xkb/symbols/%s", code);
        if (access(file, R_OK) != 0)        /* named, no file ("custom", until someone makes it) */
            continue;
        snprintf(k[n].code, sizeof k[0].code, "%s", code);
        snprintf(k[n].text, sizeof k[0].text, "%s", *d ? d : code);
        n++;
    }
    fclose(f);
    qsort(k, (size_t) n, sizeof *k, by_text);
    *out = k;
    return n;
}

static const char *text_of(const Kbd *x, int n, const char *code)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(x[i].code, code))
            return x[i].text;
    return code;
}

static void kbd_read(void)
{
    Kbd *x;
    int nx = x_layouts(&x);
    char now[256];
    kbd_now(now, sizeof now);
    char path[1024], line[512], list[256] = "";
    sx_config_path("slynx/input", path, sizeof path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        char key[32], val[256];
        if (sscanf(line, " %31[^= ] = %255s", key, val) == 2 && !strcmp(key, "layout"))
            snprintf(list, sizeof list, "%s", val);
    }
    if (f)
        fclose(f);
    int in_list = 0;                        /* the one in use first, if it isn't one of yours */
    for (char *t = list; *now && t && *t; t = strchr(t, ',') ? strchr(t, ',') + 1 : NULL)
        in_list |= (size_t) strcspn(t, ",") == strlen(now) && !strncmp(t, now, strlen(now));
    if (*now && !in_list)
        kb_add(now, text_of(x, nx, now));
    for (char *ls = list; ls;) {            /* yours, as in Input */
        char *lc = strchr(ls, ',');
        if (lc)
            *lc = 0;
        if (*ls)
            kb_add(ls, text_of(x, nx, ls));
        ls = lc ? lc + 1 : NULL;
    }
    char sym[1100];                         /* your own files */
    sx_config_path("xkb", path, sizeof path);
    snprintf(sym, sizeof sym, "%s/symbols", path);
    DIR *d = opendir(sym);
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (e->d_name[0] != '.' && e->d_type != DT_DIR && strlen(e->d_name) < sizeof KB[0].code)
            kb_add(e->d_name, e->d_name);
    if (d)
        closedir(d);
    for (int i = 0; i < nx; i++)            /* X's */
        kb_add(x[i].code, x[i].text);
    free(x);
    if (!N_KB)
        return;
    const char **items = malloc((size_t) N_KB * sizeof *items);
    if (!items)
        return;
    for (int i = 0; i < N_KB; i++)
        items[i] = KB[i].text;
    KBD = sx_dropdown_new(W, items, N_KB, 0);
    free(items);
    sx_widget_tip(KBD, _("Keyboard layout, until unlocked"));
    sx_widget_on_change(KBD, kbd_pick, NULL);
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
    int pw = sx_px(A, 360), ph = panel_height();
    int px = MX + (MW - pw) / 2, py = MY + (MH - ph) / 2;
    contrast_ink(c, px, py, pw, ph);
    if (FORTUNE && !PAD->visible) {     /* a block in the middle third, under the line (not under the board) */
        int lh = sx_font_height(A->font), widest = 0, y = py + ph + sx_px(A, 24);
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
    int pw = sx_px(A, 360), ph = panel_height(), pad = sx_px(A, 20);
    (void) w;
    int px = MX + (MW - pw) / 2, py = MY + (MH - ph) / 2, ch = sx_control_height(A);
    int lh = sx_font_height(A->font_small) + 2;
    sx_widget_place(FIELD, px + pad, py + pad, pw - 2 * pad - 2 * ch, ch);
    sx_widget_place(EYE, px + pw - pad - 2 * ch, py + pad, ch, ch);
    sx_widget_place(KEYS, px + pw - pad - ch, py + pad, ch, ch);
    if (PAD->visible) {                     /* the board: along the bottom of the main monitor */
        int bh = sx_px(A, osk_height(&OB, osk_row_px(sx_setting_get("osk", "size"))));
        sx_widget_place(PAD, MX, MY + MH - bh, MW, bh);
        osk_layout(&OB, MW, bh);
    }
    sx_widget_place(SAY, px + pad, py + pad + ch + sx_px(A, 10), pw - 2 * pad, lh);
    sx_widget_place(CAPS, px + pad, py + pad + ch + sx_px(A, 16) + lh, pw - 2 * pad, lh);
    if (KBD)                                /* the layouts, the line's width */
        sx_widget_place(KBD, px + pad, py + pad + ch + sx_px(A, 26) + 2 * lh, pw - 2 * pad, ch);
}

/* keyboard and mouse to us, the mouse kept inside our window */
static int take(void)
{
    int k = XGrabKeyboard(A->dpy, W->win, True, GrabModeAsync, GrabModeAsync, CurrentTime);
    int p = XGrabPointer(A->dpy, W->win, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                         GrabModeAsync, GrabModeAsync, W->win, None, CurrentTime);
    return k == GrabSuccess && p == GrabSuccess;
}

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
}

/* held, every quarter second: the toolkit takes the pointer again when the window maps (without
 * keeping it inside), and whatever else happened, it is ours and kept in again within 250 ms. The
 * dropdown's list open: it has them (ours too); it gives them back to the lock when it closes */
static void keep(SxApp *app, void *data)
{
    (void) data;
    if (GRABBED && !popup_open())
        take();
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
    if (ks == XK_Escape) {
        if (COMPOSE)
            xkb_compose_state_reset(COMPOSE);
        sx_entry_set(FIELD, "");
        sx_label_set(SAY, "");
        explicit_bzero(PENDING, sizeof PENDING);
        SAID = 0;
        SHOWN = 0;
        sx_entry_secret(FIELD, 1);
        sx_widget_redraw(EYE);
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
    if (ev->type == ConfigureNotify && ev->xconfigure.window == A->root) {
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
        sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_px(A, A->theme.radius));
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
        sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_px(A, A->theme.radius));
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
    int room = MH - ((MH - ph) / 2 + ph + sx_px(A, 24)) - sx_px(A, 24);
    if (!k || lines * sx_font_height(A->font) > room) {
        free(t);
        return 0;
    }
    free(FORTUNE);
    FORTUNE = t;
    return 1;
}

/* is it UTF-8 all through? */
static int valid_utf8(const unsigned char *s)
{
    while (*s) {
        int more = *s < 0x80 ? 0 : (*s & 0xe0) == 0xc0 ? 1 : (*s & 0xf0) == 0xe0 ? 2 : (*s & 0xf8) == 0xf0 ? 3 : -1;
        if (more < 0)
            return 0;
        s++;
        for (int i = 0; i < more; i++, s++)
            if ((*s & 0xc0) != 0x80)
                return 0;
    }
    return 1;
}

/* fortune's text as we can draw it (boxes otherwise): old fortune files are Latin-1, so text that
 * isn't UTF-8 is read as Latin-1; typewriter tricks (X backspace X: bold, _ backspace X: underlined)
 * give the letter; other control characters go (tabs and line ends stay) */
static char *fortune_clean(const char *in)
{
    int utf8 = valid_utf8((const unsigned char *) in);
    size_t n = strlen(in), k = 0;
    char *o = malloc(n * 2 + 1);
    if (!o)
        return NULL;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char) in[i];
        if (ch == '\b') {               /* the character before it goes (the one after stays) */
            if (k) {
                k--;
                while (k && ((unsigned char) o[k] & 0xc0) == 0x80)
                    k--;
            }
            continue;
        }
        if ((ch < 0x20 && ch != '\n' && ch != '\t') || ch == 0x7f)
            continue;
        if (ch >= 0x80 && !utf8) {      /* Latin-1 → UTF-8 */
            o[k++] = (char) (0xc0 | ch >> 6);
            o[k++] = (char) (0x80 | (ch & 0x3f));
            continue;
        }
        o[k++] = (char) ch;
    }
    o[k] = 0;
    return o;
}

static void fortune_ask(void);
static int WORDS;                       /* asked with -m: every fortune with the words came, one is picked */

/* fortune -m's answer: the fortunes it found, between lines of "%" ("%% (file)" before each file's) */
static int fortune_pick(char *all)
{
    char *start[512];
    int n = 0;
    char *p = all, *from = all;
    while (*p && n < 512) {
        char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t) (eol - p) : strlen(p);
        int sep = (len == 1 && p[0] == '%') || (len >= 2 && p[0] == '%' && p[1] == '%');
        if (sep) {
            *p = 0;                     /* the one before ends here */
            if (p > from && strspn(from, " \t\n") < (size_t) (p - from))
                start[n++] = from;
            from = eol ? eol + 1 : p + len;
        }
        p = eol ? eol + 1 : p + len;
    }
    if (*from && n < 512 && strspn(from, " \t\n") < strlen(from))
        start[n++] = from;
    /* from a random one on, the first that fits the room */
    for (int k = 0, at = n ? rand() % n : 0; k < n; k++)
        if (fortune_take(start[(at + k) % n]))
            return 1;
    return 0;
}

static void fortune_got(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    static int tries;
    /* bsd-games' fortune ends -m with exit code 1 even when it found some: then its text counts */
    char *clean = (code == 0 || WORDS) && out ? fortune_clean(out) : NULL;
    int ok = clean && *clean && (WORDS ? fortune_pick(clean) : fortune_take(clean));
    free(clean);
    if (ok) {
        sx_window_redraw(W);
        return;
    }
    if (code == 0 && !WORDS && ++tries < 5)     /* too long for the room: another one */
        fortune_ask();
}

/* the MOTD (/etc/motd) instead of a fortune: as it is, when it fits */
static void motd_show(void)
{
    FILE *f = fopen("/etc/motd", "r");
    if (!f)
        return;
    char buf[4096];
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[got] = 0;
    char *clean = fortune_clean(buf);
    if (clean && *clean && fortune_take(clean))
        sx_window_redraw(W);
    free(clean);
}

/* "Twain, Wilde" → Twain|Wilde for fortune -m (a regular expression: the words as they are) */
static int words_pattern(const char *in, char *out, size_t n)
{
    size_t o = 0;
    int words = 0;
    for (const char *p = in; *p && o + 4 < n;) {
        while (*p == ',' || *p == ' ' || *p == '\t')
            p++;
        const char *e = p;
        while (*e && *e != ',')
            e++;
        const char *end = e;
        while (end > p && (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        if (end > p) {
            if (words++)
                out[o++] = '|';
            for (const char *c = p; c < end && o + 3 < n; c++) {
                if (strchr("\\^$.|?*+()[]{}", *c))
                    out[o++] = '\\';
                out[o++] = *c;
            }
        }
        p = e;
    }
    out[o] = 0;
    return words;
}

/* fortune, when there is one (Slackware keeps it in /usr/games): asked in the background, from the
 * collections ticked in slynxsys (none: fortune's own) and with the words given there */
static void fortune_ask(void)
{
    static char path[PATH_MAX];
    if (!sx_setting_bool("lock", "fortune", 1))
        return;                         /* switched off (slynxsys → Programs → slynxlock): not even run */
    const char *src = sx_setting_get("lock", "text");
    if (src && !strcmp(src, "motd")) {
        motd_show();
        return;
    }
    if (!*path && !sx_which("fortune", path, sizeof path)) {
        if (access("/usr/games/fortune", X_OK) != 0)
            return;                     /* none: nothing, no word about it */
        snprintf(path, sizeof path, "/usr/games/fortune");
    }
    static char pattern[512], names[64][64];
    char *argv[72];
    int a = 0;
    argv[a++] = path;
    WORDS = words_pattern(sx_setting_get("lock", "fortune-words") ? sx_setting_get("lock", "fortune-words") : "",
                          pattern, sizeof pattern);
    if (WORDS) {
        argv[a++] = "-i";
        argv[a++] = "-m";
        argv[a++] = pattern;
    }
    int n = sx_fortune_collections(names, 64);
    for (int i = 0; i < n && a < 71; i++) {
        char key[80];
        snprintf(key, sizeof key, "fortune-%.63s", names[i]);
        if (sx_setting_bool("lock", key, 0))
            argv[a++] = names[i];
    }
    argv[a] = NULL;
    sx_run_async(A, argv, NULL, NULL, SX_RUN_QUIET, fortune_got, NULL);
}

int main(void)
{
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
    desk_picture();
    mon_read();
    int sw = DisplayWidth(A->dpy, DefaultScreen(A->dpy)), sh = DisplayHeight(A->dpy, DefaultScreen(A->dpy));
    W = sx_popup_new(A, 0, 0, sw, sh, paint, NULL, NULL);
    FIELD = sx_entry_new(W, "", _("PASSWERD PLZ"));
    sx_entry_secret(FIELD, 1);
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
