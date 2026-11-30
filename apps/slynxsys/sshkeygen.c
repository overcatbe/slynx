/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → SSH: a new key, and a new passphrase for one you have. Both run ssh-keygen.
 *
 *   New key            every choice ssh-keygen has for a key of your own: the type (Ed25519, ECDSA,
 *                      RSA; on a security key: Ed25519-SK, ECDSA-SK, offered when one is plugged in),
 *                      its size, the file (never one that's there already), the comment, the
 *                      passphrase, the format (OpenSSH; PEM or PKCS8 for RSA and ECDSA, which old
 *                      tools want), the KDF rounds (how slow guessing the passphrase is), the
 *                      security key's options (-O resident, verify-required, no-touch-required,
 *                      application=, user=) and its PIN. Then, if an ssh-agent runs, into the agent.
 *                      Afterwards a window with the fingerprint and the randomart picture.
 *   Change passphrase  ssh-keygen -p: the old one (only asked when the key has one), the new one, the
 *                      rounds; the format the key is in stays (without -m, -p writes OpenSSH format:
 *                      a PEM key would quietly change). Only the private file's first line is read
 *                      here, for that format; ssh-keygen -y -P "" tells whether it has a passphrase.
 *
 * Passphrases and PINs never go on a command line (-N, -P: anyone can read those in ps). ssh-keygen
 * runs on a pty of its own, as if typed: each answer is written once its prompt has appeared (it
 * throws away what was typed ahead), each prompt answered at most so often, anything else ends it.
 * The answers are wiped from memory when the job ends. */
#define _GNU_SOURCE
#include "sys.h"
#include "sshkeygen.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

/* ---- ssh-keygen on a pty ---- */
typedef struct Job Job;
struct Job {
    pid_t pid;
    int fd;
    char *out;                      /* everything it said (no secrets: it reads them with echo off) */
    size_t len, cap, seen;          /* seen: up to here prompts are answered */
    char *pass_old, *pass_new, *pin;
    int n_old, n_new, n_pin, gave_up, touched;
    void (*done)(Job *j, int code); /* it ended: code its exit code (-1: we ended it) */
    void (*touch)(Job *j);          /* it waits for a touch on the security key */
    void *data;
};

static char *secret_dup(const char *s)
{
    return s && *s ? strdup(s) : NULL;
}

static void secret_free(char **s)
{
    if (*s) {
        explicit_bzero(*s, strlen(*s));
        free(*s);
        *s = NULL;
    }
}

static void job_free(Job *j)
{
    secret_free(&j->pass_old);
    secret_free(&j->pass_new);
    secret_free(&j->pin);
    if (j->out) {
        explicit_bzero(j->out, j->cap);
        free(j->out);
    }
    free(j);
}

static void job_reap(Job *j)
{
    sx_unwatch(sys_app(), j->fd);
    close(j->fd);
    j->fd = -1;
}

/* the window went: it ends, nobody is told */
static void job_cancel(Job *j)
{
    if (!j)
        return;
    kill(j->pid, SIGTERM);
    job_reap(j);
    while (waitpid(j->pid, NULL, 0) < 0 && errno == EINTR)
        ;
    job_free(j);
}

static void say(Job *j, const char *s)
{
    char nl = '\n';
    if (s && *s && write(j->fd, s, strlen(s)) < 0) {
    }
    if (write(j->fd, &nl, 1) < 0) {
    }
}

/* what it asks now (the text after the last answer, ending in ':' or '?'): the answer, once */
static void answer(Job *j)
{
    char tail[600];
    size_t n = j->len - j->seen;
    if (n >= sizeof tail)
        n = sizeof tail - 1;
    memcpy(tail, j->out + j->len - n, n);
    tail[n] = 0;
    for (char *t = tail; *t; t++)
        *t = (char) tolower((unsigned char) *t);
    if (!j->touched && j->touch && strstr(tail, "touch")) {
        j->touched = 1;
        j->touch(j);
    }
    while (n && (tail[n - 1] == ' ' || tail[n - 1] == '\t'))
        tail[--n] = 0;
    if (!n || (tail[n - 1] != ':' && tail[n - 1] != '?'))
        return;
    j->seen = j->len;
    char *last = strrchr(tail, '\n');   /* the prompt: its own line */
    const char *p = last ? last + 1 : tail;
    if (strstr(p, "overwrite"))
        say(j, "n");                    /* never: the window checked there's no file by that name */
    else if (strstr(p, "old passphrase") && j->n_old++ == 0)
        say(j, j->pass_old);
    else if (strstr(p, "old passphrase"))
        j->gave_up = 1;
    else if (strstr(p, "passphrase") && j->n_new++ < 2)
        say(j, j->pass_new);            /* the new one and again; ssh-add's "Enter passphrase for" */
    else if (strstr(p, "pin") && j->n_pin++ == 0)
        say(j, j->pin);
    else
        j->gave_up = 1;                 /* a question we have no answer for, or asked again: wrong */
    if (j->gave_up)
        kill(j->pid, SIGTERM);
}

static void job_ready(SxApp *app, void *data)
{
    (void) app;
    Job *j = data;
    for (;;) {
        if (j->cap - j->len < 1024) {
            size_t cap = j->cap ? j->cap * 2 : 4096;
            char *o = malloc(cap);
            if (!o && !j->out) {
                kill(j->pid, SIGTERM);  /* no memory at all: it ends, as if it failed */
                j->gave_up = 1;
                j->out = calloc(1, 1);
                j->cap = 1;
            }
            if (!o)
                break;
            if (j->out) {
                memcpy(o, j->out, j->len);
                explicit_bzero(j->out, j->cap);
                free(j->out);
            }
            j->out = o, j->cap = cap;
        }
        ssize_t k = read(j->fd, j->out + j->len, j->cap - j->len - 1);
        if (k < 0 && errno == EINTR)
            continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            j->out[j->len] = 0;
            answer(j);
            return;
        }
        if (k <= 0)
            break;                      /* EIO: it has ended (nobody holds the pty's other side) */
        j->len += (size_t) k;
    }
    j->out[j->len] = 0;
    job_reap(j);
    int st = 0, code = -1;
    while (waitpid(j->pid, &st, 0) < 0 && errno == EINTR)
        ;
    if (WIFEXITED(st) && !j->gave_up)
        code = WEXITSTATUS(st);
    /* the \r a terminal puts before every \n: gone, so the window can show the lines */
    size_t w = 0;
    for (size_t r = 0; r < j->len; r++)
        if (j->out[r] != '\r')
            j->out[w++] = j->out[r];
    j->len = w;
    j->out[w] = 0;
    j->done(j, code);
    job_free(j);
}

static Job *job_start(char *const argv[], const char *pass_old, const char *pass_new, const char *pin,
                      void (*done)(Job *, int), void (*touch)(Job *), void *data)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master < 0 || grantpt(master) || unlockpt(master)) {
        if (master >= 0)
            close(master);
        return NULL;
    }
    char slave_name[64];
    if (ptsname_r(master, slave_name, sizeof slave_name)) {
        close(master);
        return NULL;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(master);
        return NULL;
    }
    if (pid == 0) {
        setsid();
        int slave = open(slave_name, O_RDWR);
        if (slave < 0)
            _exit(127);
        ioctl(slave, TIOCSCTTY, 0);
        struct termios tio;
        if (tcgetattr(slave, &tio) == 0) {
            tio.c_lflag &= (tcflag_t) ~(ECHO | ECHONL);
            tcsetattr(slave, TCSANOW, &tio);
        }
        dup2(slave, 0), dup2(slave, 1), dup2(slave, 2);
        sx_close_from(3);
        signal(SIGPIPE, SIG_DFL), signal(SIGINT, SIG_DFL), signal(SIGCHLD, SIG_DFL);
        setenv("LC_ALL", "C", 1);       /* its prompts as we read them */
        unsetenv("SSH_ASKPASS"), unsetenv("SSH_ASKPASS_REQUIRE"), unsetenv("DISPLAY");
        execvp(argv[0], argv);
        _exit(127);
    }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    Job *j = calloc(1, sizeof *j);
    j->pid = pid, j->fd = master;
    j->pass_old = secret_dup(pass_old), j->pass_new = secret_dup(pass_new), j->pin = secret_dup(pin);
    j->done = done, j->touch = touch, j->data = data;
    if (!sx_watch(sys_app(), master, job_ready, j)) {
        kill(pid, SIGTERM);
        close(master);
        waitpid(pid, NULL, 0);
        job_free(j);
        return NULL;
    }
    return j;
}

/* its last line that says something: for the status strip */
static void last_line(const char *out, char *msg, size_t n)
{
    *msg = 0;
    const char *s = out ? out : "";
    while (*s) {
        size_t l = strcspn(s, "\n");
        if (l)
            snprintf(msg, n, "%.*s", (int) l, s);
        s += l;
        if (*s)
            s++;
    }
}

/* ---- little helpers ---- */
static const char *home(void)
{
    const char *h = getenv("HOME");
    return h && *h ? h : "/";
}

static void tilde(const char *path, char *out, size_t n)
{
    size_t hl = strlen(home());
    if (!strncmp(path, home(), hl) && (path[hl] == '/' || !path[hl]))
        snprintf(out, n, "~%s", path + hl);
    else
        snprintf(out, n, "%s", path);
}

static int exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

static int plain_name(const char *s)
{
    if (!*s || *s == '.' || strlen(s) > 120)
        return 0;
    for (const char *c = s; *c; c++)
        if (!isalnum((unsigned char) *c) && !strchr("._-@+", *c))
            return 0;
    size_t l = strlen(s);
    return !(l >= 4 && !strcmp(s + l - 4, ".pub"));
}

static int agent_there(void)
{
    const char *s = getenv("SSH_AUTH_SOCK");
    struct stat st;
    return s && *s && stat(s, &st) == 0 && S_ISSOCK(st.st_mode);
}

/* a FIDO security key plugged in: a hidraw device whose report descriptor has the FIDO usage page
 * (06 D0 F1). Read from /sys, which everyone may; nothing is sent to the key */
static int security_key_there(void)
{
    glob_t g;
    int found = 0;
    if (glob("/sys/class/hidraw/*/device/report_descriptor", 0, NULL, &g) != 0)
        return 0;
    for (size_t i = 0; i < g.gl_pathc && !found; i++) {
        FILE *f = fopen(g.gl_pathv[i], "rb");
        if (!f)
            continue;
        unsigned char b[4096];
        size_t n = fread(b, 1, sizeof b, f);
        fclose(f);
        for (size_t k = 0; k + 2 < n; k++)
            if (b[k] == 0x06 && b[k + 1] == 0xd0 && b[k + 2] == 0xf1) {
                found = 1;
                break;
            }
    }
    globfree(&g);
    return found;
}

/* ---- the randomart picture: ssh-keygen's lines, in the theme's fixed-width font ---- */
typedef struct {
    SxWidget base;                  /* first: the window frees it as an SxWidget */
    char lines[16][64];
    int n;
    XftFont *font;
} Art;

static XftFont *art_font(Art *a)
{
    if (!a->font)
        a->font = sx_font_open(a->base.win->app, sx_theme_get("font-mono"));
    return a->font;
}

static void art_size(SxWidget *w, int *width, int *height)
{
    Art *a = (Art *) w;
    XftFont *f = art_font(a);
    int cw = f ? sx_text_width(w->win->app, f, "M") : 8, lh = f ? sx_font_height(f) : 16;
    *width = cw * 20;
    *height = lh * a->n;
}

static void art_paint(SxWidget *w, SxCanvas *c)
{
    Art *a = (Art *) w;
    XftFont *f = art_font(a);
    if (!f)
        return;
    int lh = sx_font_height(f);
    for (int i = 0; i < a->n; i++)
        sx_text(c, f, &w->win->app->theme.fg, w->x, w->y + i * lh, a->lines[i]);
}

static void art_destroy(SxWidget *w)
{
    Art *a = (Art *) w;
    if (a->font)
        XftFontClose(w->win->app->dpy, a->font);
}

static const SxClass ART = { .name = "randomart", .paint = art_paint, .size = art_size, .destroy = art_destroy };

static SxWidget *art_new(SxWindow *win, const char *out)
{
    Art *a = calloc(1, sizeof *a);
    const char *s = out ? strstr(out, "\n+") : NULL;
    while (s && *s && a->n < 16) {
        s++;
        size_t l = strcspn(s, "\n");
        if (!l || (*s != '+' && *s != '|'))
            break;
        snprintf(a->lines[a->n++], sizeof a->lines[0], "%.*s", (int) l, s);
        s += l;
    }
    a->base.cls = &ART;
    a->base.visible = 1;
    sx_window_add(win, &a->base);
    return &a->base;
}

/* ---- the window after: where it is, its fingerprint and picture, Copy ---- */
typedef struct {
    SysDialog *d;
    char pub[PATH_MAX + 8];
} Made;

static void made_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
}

static void made_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void made_copy(SxWidget *w, void *data)
{
    (void) w;
    Made *m = sys_dialog_data(data);
    FILE *f = fopen(m->pub, "r");
    char line[16384] = "";
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = 0;
        fclose(f);
    }
    line[strcspn(line, "\r\n")] = 0;
    if (!*line) {
        sys_dialog_status(m->d, _("Couldn't read the public key."));
        return;
    }
    sx_clip_set(sys_app(), line, 0);
    sys_dialog_status(m->d, _("The public key is on the clipboard: paste it where it should let you in."));
}

static void made_open(const char *pub, const char *out, const char *agent_said)
{
    Made *m = calloc(1, sizeof *m);
    snprintf(m->pub, sizeof m->pub, "%s", pub);
    m->d = sys_dialog_new(N_("Your new key"), "", 560, 620, made_gone, m);
    if (!m->d) {
        free(m);
        return;
    }
    SysForm *f = sys_dialog_form(m->d);
    SxWindow *win = form_window(f);
    char priv[PATH_MAX], tp[PATH_MAX], tq[PATH_MAX], s[3 * PATH_MAX];
    snprintf(priv, sizeof priv, "%.*s", (int) (strlen(pub) - 4), pub);
    tilde(priv, tp, sizeof tp);
    tilde(pub, tq, sizeof tq);
    snprintf(s, sizeof s, _("%s: the private half. Only you can read it; it never leaves this machine.\n"
                            "%s: the public half. That's the one you give to servers and GitHub."), tp, tq);
    form_text(f, s);
    char fp[300] = "";
    const char *at = out ? strstr(out, "fingerprint is:\n") : NULL;
    if (at)                             /* "SHA256:… comment": the hash (the comment is said above) */
        snprintf(fp, sizeof fp, "%.*s", (int) strcspn(at + 16, " \n"), at + 16);
    char fl[400];
    snprintf(fl, sizeof fl, _("Fingerprint: %s"), fp);
    form_wide(f, sx_para_new(win, fl, SX_LABEL_NORMAL));
    form_text(f, _("Its picture (randomart): the same key always draws the same one, so two of them are easy to "
                   "compare by eye."));
    form_wide(f, art_new(win, out));
    if (agent_said && *agent_said)
        form_text(f, agent_said);
    sys_dialog_button(m->d, _("Close"), SX_BUTTON_NORMAL, made_close);
    sys_dialog_button(m->d, _("Copy public key"), SX_BUTTON_ACCENT, made_copy);
    sys_dialog_ready(m->d);
}

/* ---- New key ---- */
enum { G_SIZE = 1, G_FMT, G_ROUNDS, G_SK, G_AGENT };

typedef struct {
    const char *name, *type, *file;
    const char *const *sizes;       /* NULL: one size only */
    int n_sizes, dflt_size, sk, formats;
    const char *about;
} KeyType;

static const char *const ECDSA_SIZES[] = { "256", "384", "521" };
static const char *const RSA_SIZES[] = { "3072", "4096", "8192" };

static const KeyType TYPES[] = {
    { N_("Ed25519"), "ed25519", "id_ed25519", NULL, 0, 0, 0, 0,
      N_("Short, fast and safe: the right choice almost everywhere (OpenSSH 6.5 and newer, GitHub, GitLab).") },
    { N_("ECDSA"), "ecdsa", "id_ecdsa", ECDSA_SIZES, 3, 0, 0, 1,
      N_("The NIST curves: for servers and devices that want them and don't know Ed25519.") },
    { N_("RSA"), "rsa", "id_rsa", RSA_SIZES, 3, 0, 0, 1,
      N_("For old servers and devices that know nothing newer. 3072 bits is enough; bigger is slower to "
         "use and only a little safer.") },
    { N_("Ed25519 on a security key"), "ed25519-sk", "id_ed25519_sk", NULL, 0, 0, 1, 0,
      N_("The private key stays inside the security key: each login needs it plugged in and a touch. The "
         "server needs OpenSSH 8.2 or newer.") },
    { N_("ECDSA on a security key"), "ecdsa-sk", "id_ecdsa_sk", NULL, 0, 0, 1, 0,
      N_("The same, for security keys that don't do Ed25519 (older ones often don't).") },
};
#define N_TYPES (int) (sizeof TYPES / sizeof TYPES[0])

static const char *const FORMATS[] = { N_("OpenSSH (the default)"), N_("PEM"), N_("PKCS8") };
static const char *const FORMAT_ARG[] = { NULL, "PEM", "PKCS8" };
static const char *const LIFETIMES[] = { N_("Until you log out"), N_("For an hour"), N_("For 8 hours"), N_("For a day") };
static const char *const LIFETIME_ARG[] = { NULL, "3600", "28800", "86400" };

typedef struct {
    SysDialog *d;
    void (*done)(const char *pub);
    int type_of[N_TYPES];           /* the dropdown's rows → TYPES (the security-key ones only with a key) */
    const char *type_names[N_TYPES];
    int n_types, type;
    char folder[PATH_MAX], auto_name[160];
    SxWidget *types, *size, *about, *name, *folder_label, *comment, *pass, *again, *pass_note, *format, *rounds,
        *rounds_note, *resident, *verify, *notouch, *app, *user, *pin, *agent, *lifetime, *create;
    int choosing;
    Job *job;
    char pub[PATH_MAX + 8];
    char *keep_pass;                /* for the agent after: wiped then */
    int lifetime_pick;
    char *made_out;
} New;

static New *NEW;                    /* one at a time */

static void new_set_name(New *n)
{
    const KeyType *t = &TYPES[n->type];
    char p[PATH_MAX + 200], name[160];
    snprintf(name, sizeof name, "%s", t->file);
    for (int i = 2; i < 100; i++) {
        snprintf(p, sizeof p, "%s/%s", n->folder, name);
        char pp[PATH_MAX + 210];
        snprintf(pp, sizeof pp, "%s.pub", p);
        if (!exists(p) && !exists(pp))
            break;
        snprintf(name, sizeof name, "%s_%d", t->file, i);
    }
    const char *now = sx_entry_get(n->name);
    if (!*now || !strcmp(now, n->auto_name)) {   /* not one you typed: it follows the type */
        sx_entry_set(n->name, name);
        snprintf(n->auto_name, sizeof n->auto_name, "%s", name);
    }
}

static void new_show(New *n)
{
    SysForm *f = sys_dialog_form(n->d);
    const KeyType *t = &TYPES[n->type];
    form_show_group(f, G_SIZE, t->sizes != NULL);
    form_show_group(f, G_FMT, t->formats);
    if (!t->formats)
        sx_dropdown_set(n->format, 0);
    form_show_group(f, G_ROUNDS, sx_dropdown_get(n->format) == 0);  /* PEM, PKCS8: their own encryption */
    form_show_group(f, G_SK, t->sk);
    sx_label_set(n->about, _(t->about));
}

static void new_on_type(SxWidget *w, void *data)
{
    (void) data;
    New *n = NEW;
    int row = sx_dropdown_get(w);
    if (!n || row < 0 || row >= n->n_types)
        return;
    n->type = n->type_of[row];
    const KeyType *t = &TYPES[n->type];
    if (t->sizes)
        sx_dropdown_set_items(n->size, t->sizes, t->n_sizes, t->dflt_size);
    new_set_name(n);
    new_show(n);
}

static void new_on_format(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (NEW)
        new_show(NEW);
}

static void new_on_rounds(SxWidget *w, void *data)
{
    (void) data;
    if (!NEW)
        return;
    int r = atoi(sx_entry_get(w));
    sx_label_set(NEW->rounds_note, r > 100 ? _("That many: unlocking the key will take a few seconds each time.")
                                           : _("How slow guessing the passphrase is (and unlocking it: a moment). "
                                               "16 is ssh's default."));
}

static void folder_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    New *n = NEW;
    if (!n)
        return;
    n->choosing = 0;
    char p[PATH_MAX] = "";
    if (code == 0 && out)
        snprintf(p, sizeof p, "%.*s", (int) strcspn(out, "\n"), out);
    struct stat st;
    if (!*p || stat(p, &st) != 0 || !S_ISDIR(st.st_mode))
        return;
    snprintf(n->folder, sizeof n->folder, "%s", p);
    char t[PATH_MAX];
    tilde(p, t, sizeof t);
    sx_label_set(n->folder_label, t);
    new_set_name(n);
}

static void new_on_choose(SxWidget *w, void *data)
{
    (void) w; (void) data;
    New *n = NEW;
    if (!n || n->choosing)
        return;
    char *argv[] = { "millersx", "--choose", "folder", n->folder, NULL };
    if (sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_QUIET, folder_chosen, NULL) >= 0)
        n->choosing = 1;
}

static void wipe_entry(SxWidget *w)
{
    if (w)
        sx_entry_set(w, "");
}

static void new_finish(New *n, const char *agent_said)
{
    secret_free(&n->keep_pass);
    char pub[PATH_MAX + 8];
    snprintf(pub, sizeof pub, "%s", n->pub);
    char *out = n->made_out;
    n->made_out = NULL;
    void (*done)(const char *) = n->done;
    sys_dialog_close(n->d);             /* n is gone after this */
    made_open(pub, out, agent_said);
    free(out);
    if (done)
        done(pub);
}

static void agent_done(Job *j, int code)
{
    New *n = j->data;
    if (n != NEW)
        return;
    n->job = NULL;
    char msg[400], said[300];
    last_line(j->out, said, sizeof said);
    if (code == 0)
        snprintf(msg, sizeof msg, "%s", _("It's in the agent now: ssh uses it without asking for the passphrase."));
    else
        snprintf(msg, sizeof msg, _("It isn't in the agent (%s). The key itself is made."), *said ? said : "ssh-add");
    new_finish(n, msg);
}

static void new_done(Job *j, int code)
{
    New *n = j->data;
    if (n != NEW)
        return;
    n->job = NULL;
    if (code != 0) {
        secret_free(&n->keep_pass);
        char said[300], msg[400];
        last_line(j->out, said, sizeof said);
        if (j->gave_up && j->n_pin > 0)
            snprintf(msg, sizeof msg, "%s", _("The security key's PIN isn't right (or it wants one: type it above)."));
        else if (j->gave_up)
            snprintf(msg, sizeof msg, _("ssh-keygen asked something unexpected: %s"), said);
        else if (strstr(j->out, "PIN") && !j->pin)
            snprintf(msg, sizeof msg, "%s", _("The security key wants its PIN: type it above."));
        else
            snprintf(msg, sizeof msg, _("No key made: %s"), *said ? said : _("ssh-keygen didn't start"));
        sys_dialog_status(n->d, msg);
        sx_widget_disable(n->create, 0);
        return;
    }
    n->made_out = strdup(j->out);
    if (sx_check_get(n->agent) && agent_there()) {
        char priv[PATH_MAX];
        snprintf(priv, sizeof priv, "%.*s", (int) (strlen(n->pub) - 4), n->pub);
        const char *life = LIFETIME_ARG[n->lifetime_pick];
        char *argv[6];
        int a = 0;
        argv[a++] = "ssh-add";
        if (life)
            argv[a++] = "-t", argv[a++] = (char *) life;
        argv[a++] = priv;
        argv[a] = NULL;
        sys_dialog_status(n->d, _("Into the agent …"));
        n->job = job_start(argv, NULL, n->keep_pass, NULL, agent_done, NULL, n);
        secret_free(&n->keep_pass);
        if (n->job)
            return;
        new_finish(n, _("It isn't in the agent (ssh-add didn't start). The key itself is made."));
        return;
    }
    new_finish(n, NULL);
}

static void new_touch(Job *j)
{
    New *n = j->data;
    if (n == NEW)
        sys_dialog_status(n->d, _("Touch your security key now."));
}

static void new_create(SxWidget *w, void *data)
{
    (void) w; (void) data;
    New *n = NEW;
    if (!n || n->job)
        return;
    const KeyType *t = &TYPES[n->type];
    const char *name = sx_entry_get(n->name), *comment = sx_entry_get(n->comment), *pass = sx_entry_get(n->pass),
               *again = sx_entry_get(n->again), *app = sx_entry_get(n->app), *user = sx_entry_get(n->user);
    if (!plain_name(name)) {
        sys_dialog_status(n->d, _("The name: letters, digits, . _ - @ + (not starting with a dot, not ending in .pub)."));
        return;
    }
    char priv[PATH_MAX], pub[PATH_MAX + 8];
    if (snprintf(priv, sizeof priv, "%s/%s", n->folder, name) >= (int) sizeof priv) {
        sys_dialog_status(n->d, _("That path is too long."));
        return;
    }
    snprintf(pub, sizeof pub, "%s.pub", priv);
    if (exists(priv) || exists(pub)) {
        sys_dialog_status(n->d, _("There's a file by that name already: pick another name."));
        return;
    }
    if (strlen(comment) > 200 || strpbrk(comment, "\n\r")) {
        sys_dialog_status(n->d, _("The comment: one line, up to 200 characters."));
        return;
    }
    if (strcmp(pass, again)) {
        sys_dialog_status(n->d, _("The two passphrases aren't the same."));
        return;
    }
    if (*pass && strlen(pass) < 5) {
        sys_dialog_status(n->d, _("A passphrase needs 5 characters at least (or none at all)."));
        return;
    }
    int fmt = t->formats ? sx_dropdown_get(n->format) : 0;
    int rounds = atoi(sx_entry_get(n->rounds));
    if (fmt == 0 && (rounds < 1 || rounds > 1000)) {
        sys_dialog_status(n->d, _("The rounds: 1 to 1000 (16 is ssh's default)."));
        return;
    }
    if (t->sk && *app && strncmp(app, "ssh:", 4)) {
        sys_dialog_status(n->d, _("The application name starts with ssh: (like ssh:work)."));
        return;
    }
    if (t->sk && (strlen(app) > 64 || strlen(user) > 64 || strpbrk(app, " \t\n") || strpbrk(user, "\n"))) {
        sys_dialog_status(n->d, _("The application and the user: one word each, up to 64 characters."));
        return;
    }
    mkdir(n->folder, 0700);
    char *argv[32], size[8], ra[8], o_app[96], o_user[96];
    int a = 0;
    argv[a++] = "ssh-keygen";
    argv[a++] = "-t", argv[a++] = (char *) t->type;
    if (t->sizes) {
        int s = sx_dropdown_get(n->size);
        snprintf(size, sizeof size, "%s", t->sizes[s >= 0 && s < t->n_sizes ? s : t->dflt_size]);
        argv[a++] = "-b", argv[a++] = size;
    }
    argv[a++] = "-f", argv[a++] = priv;
    argv[a++] = "-C", argv[a++] = (char *) comment;
    if (fmt == 0) {
        snprintf(ra, sizeof ra, "%d", rounds);
        argv[a++] = "-a", argv[a++] = ra;
    } else {
        argv[a++] = "-m", argv[a++] = (char *) FORMAT_ARG[fmt];
    }
    if (t->sk) {
        if (sx_check_get(n->resident))
            argv[a++] = "-O", argv[a++] = "resident";
        if (sx_check_get(n->verify))
            argv[a++] = "-O", argv[a++] = "verify-required";
        if (sx_check_get(n->notouch))
            argv[a++] = "-O", argv[a++] = "no-touch-required";
        if (*app) {
            snprintf(o_app, sizeof o_app, "application=%s", app);
            argv[a++] = "-O", argv[a++] = o_app;
        }
        if (*user) {
            snprintf(o_user, sizeof o_user, "user=%s", user);
            argv[a++] = "-O", argv[a++] = o_user;
        }
    }
    argv[a] = NULL;
    snprintf(n->pub, sizeof n->pub, "%s", pub);
    n->lifetime_pick = sx_dropdown_get(n->lifetime);
    if (n->lifetime_pick < 0 || n->lifetime_pick > 3)
        n->lifetime_pick = 0;
    secret_free(&n->keep_pass);
    n->keep_pass = secret_dup(pass);
    n->job = job_start(argv, NULL, pass, t->sk ? sx_entry_get(n->pin) : NULL, new_done, new_touch, n);
    if (!n->job) {
        secret_free(&n->keep_pass);
        sys_dialog_status(n->d, _("ssh-keygen didn't start: is OpenSSH installed?"));
        return;
    }
    wipe_entry(n->pass), wipe_entry(n->again), wipe_entry(n->pin);
    sx_widget_disable(n->create, 1);
    sys_dialog_status(n->d, t->sk ? _("Making the key: your security key may blink, touch it then.")
                                   : _("Making the key …"));
}

static void new_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void new_gone(SysDialog *d, void *data)
{
    (void) d;
    New *n = data;
    job_cancel(n->job);
    secret_free(&n->keep_pass);
    free(n->made_out);
    if (NEW == n)
        NEW = NULL;
    free(n);
}

void sshkey_new_open(void (*done)(const char *pub))
{
    if (NEW) {
        sys_dialog_raise(NEW->d);
        return;
    }
    New *n = calloc(1, sizeof *n);
    n->done = done;
    n->d = sys_dialog_new(N_("New SSH key"), _("A key of your own, to log in to servers and GitHub without a password."),
                          640, 720, new_gone, n);
    if (!n->d) {
        free(n);
        return;
    }
    NEW = n;
    SysForm *f = sys_dialog_form(n->d);
    SxWindow *win = form_window(f);
    int sk = security_key_there();
    for (int i = 0; i < N_TYPES; i++)
        if (!TYPES[i].sk || sk) {
            n->type_of[n->n_types] = i;
            n->type_names[n->n_types++] = TYPES[i].name;
        }
    snprintf(n->folder, sizeof n->folder, "%s/.ssh", home());

    form_heading(f, N_("The key"));
    n->types = sx_dropdown_new(win, n->type_names, n->n_types, 0);
    sx_widget_on_change(n->types, new_on_type, NULL);
    form_row(f, N_("Type"), n->types);
    n->about = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, n->about);
    if (!sk)
        form_text(f, _("A security key (YubiKey, Nitrokey, SoloKey …) plugged in: its two types show here too "
                       "(close this window and open it again)."));
    form_group(f, G_SIZE);
    n->size = sx_dropdown_new(win, RSA_SIZES, 3, 0);
    form_row(f, N_("Size (bits)"), n->size);
    form_group(f, 0);
    n->name = sx_entry_new(win, "", _("its file name"));
    sx_entry_chars(n->name, 30);
    form_row(f, N_("Name"), n->name);
    char t[PATH_MAX];
    tilde(n->folder, t, sizeof t);
    n->folder_label = sx_label_new(win, t, SX_LABEL_NORMAL);
    SxWidget *choose = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(choose, new_on_choose, NULL);
    SxWidget *fl[] = { n->folder_label, choose };
    form_line(f, N_("Folder"), fl, 2);
    char who[200], host[64] = "";
    struct passwd *pw = getpwuid(getuid());
    gethostname(host, sizeof host - 1);
    snprintf(who, sizeof who, "%s@%s", pw ? pw->pw_name : "me", host);
    n->comment = sx_entry_new(win, who, _("a label: you@this-machine, work laptop …"));
    sx_entry_chars(n->comment, 30);
    form_row(f, N_("Comment"), n->comment);
    form_text(f, _("The comment goes into the public key as it is: it's how you tell your keys apart on a server "
                   "or on GitHub."));

    form_heading(f, N_("Protection"));
    n->pass = sx_entry_new(win, "", _("empty: no passphrase"));
    sx_entry_secret(n->pass, 1);
    form_row(f, N_("Passphrase"), n->pass);
    n->again = sx_entry_new(win, "", "");
    sx_entry_secret(n->again, 1);
    form_row(f, N_("Again"), n->again);
    form_text(f, _("With a passphrase, a copy of the file is no use to anyone without it. Without one, whoever "
                   "gets the file can use the key."));
    form_group(f, G_FMT);
    n->format = sx_dropdown_new(win, FORMATS, 3, 0);
    sx_widget_on_change(n->format, new_on_format, NULL);
    form_row(f, N_("Format"), n->format);
    form_text(f, _("PEM and PKCS8: only for old tools that can't read OpenSSH's own format."));
    form_group(f, G_ROUNDS);
    n->rounds = sx_entry_new(win, "16", "");
    sx_entry_spin(n->rounds, 1, 1000);
    sx_entry_live(n->rounds, 1);
    sx_widget_on_change(n->rounds, new_on_rounds, NULL);
    form_row(f, N_("Rounds"), n->rounds);
    n->rounds_note = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, n->rounds_note);

    form_group(f, G_SK);
    form_heading(f, N_("Security key"));
    n->resident = sx_check_new(win, _("Keep it on the security key (resident): take the key to another computer "
                                      "and get it back with ssh-keygen -K"), 0);
    form_wide(f, n->resident);
    n->verify = sx_check_new(win, _("Ask for the security key's PIN at every login (verify-required)"), 0);
    form_wide(f, n->verify);
    n->notouch = sx_check_new(win, _("No touch needed to log in (no-touch-required; the server has to allow it)"), 0);
    form_wide(f, n->notouch);
    n->app = sx_entry_new(win, "", _("ssh: (the default), or ssh:something"));
    sx_entry_chars(n->app, 30);
    form_row(f, N_("Application"), n->app);
    n->user = sx_entry_new(win, "", _("for several resident keys on one security key"));
    sx_entry_chars(n->user, 30);
    form_row(f, N_("User"), n->user);
    n->pin = sx_entry_new(win, "", _("if the security key has one"));
    sx_entry_secret(n->pin, 1);
    form_row(f, N_("PIN"), n->pin);

    form_group(f, 0);
    form_heading(f, N_("After making it"));
    if (agent_there()) {
        n->agent = sx_check_new(win, _("Add it to the agent (ssh-agent): no passphrase to type until then"), 0);
        form_wide(f, n->agent);
        n->lifetime = sx_dropdown_new(win, LIFETIMES, 4, 0);
        form_row(f, N_("In the agent"), n->lifetime);
    } else {
        n->agent = sx_check_new(win, "", 0);
        n->lifetime = sx_dropdown_new(win, LIFETIMES, 4, 0);
        sx_widget_show(n->agent, 0);
        sx_widget_show(n->lifetime, 0);
        form_text(f, _("No ssh-agent runs in this session, so there's no agent to add it to."));
    }
    form_text(f, _("Then a window with its fingerprint and Copy public key. Sending it to a server is up to you "
                   "(paste it there, or ssh-copy-id)."));

    sys_dialog_button(n->d, _("Close"), SX_BUTTON_NORMAL, new_close);
    n->create = sys_dialog_button(n->d, _("Create"), SX_BUTTON_ACCENT, new_create);
    new_set_name(n);
    new_show(n);
    new_on_rounds(n->rounds, NULL);
    sys_dialog_ready(n->d);
}

/* ---- Change passphrase ---- */
typedef struct {
    SysDialog *d;
    void (*done)(const char *pub);
    char pub[PATH_MAX], priv[PATH_MAX];
    int has_pass, fmt, formats;     /* fmt: what it is in now (FORMATS) */
    SxWidget *old, *pass, *again, *format, *rounds, *change;
    Job *job;
} Pass;

static Pass *PASS;

/* only the first line, for the format: "-----BEGIN OPENSSH PRIVATE KEY-----" … */
static int key_format(const char *priv)
{
    char l[80] = "";
    FILE *f = fopen(priv, "r");
    if (f) {
        if (!fgets(l, sizeof l, f))
            l[0] = 0;
        fclose(f);
    }
    int fmt = strstr(l, "OPENSSH") ? 0 : strstr(l, "RSA PRIVATE") || strstr(l, "EC PRIVATE") ? 1
            : strstr(l, "BEGIN PRIVATE") || strstr(l, "BEGIN ENCRYPTED PRIVATE") ? 2 : 0;
    explicit_bzero(l, sizeof l);
    return fmt;
}

static void pass_show(Pass *p)
{
    form_show_group(sys_dialog_form(p->d), G_ROUNDS, sx_dropdown_get(p->format) == 0);
}

static void pass_on_format(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (PASS)
        pass_show(PASS);
}

static void pass_done(Job *j, int code)
{
    Pass *p = j->data;
    if (p != PASS)
        return;
    p->job = NULL;
    if (code != 0) {
        char said[300], msg[400];
        last_line(j->out, said, sizeof said);
        if (strstr(j->out, "incorrect passphrase") || (j->gave_up && j->n_old))
            snprintf(msg, sizeof msg, "%s", _("The old passphrase isn't right: nothing changed."));
        else
            snprintf(msg, sizeof msg, _("Nothing changed: %s"), *said ? said : _("ssh-keygen didn't start"));
        sys_dialog_status(p->d, msg);
        sx_widget_disable(p->change, 0);
        return;
    }
    char pub[PATH_MAX + 8];
    snprintf(pub, sizeof pub, "%s", p->pub);
    void (*done)(const char *) = p->done;
    sys_dialog_close(p->d);
    sys_status(_("The passphrase is changed."));
    if (done)
        done(pub);
}

static void pass_change(SxWidget *w, void *data)
{
    (void) w; (void) data;
    Pass *p = PASS;
    if (!p || p->job)
        return;
    const char *old = p->old ? sx_entry_get(p->old) : "", *pass = sx_entry_get(p->pass),
               *again = sx_entry_get(p->again);
    if (p->has_pass && !*old) {
        sys_dialog_status(p->d, _("Type the old passphrase first."));
        return;
    }
    if (strcmp(pass, again)) {
        sys_dialog_status(p->d, _("The two new passphrases aren't the same."));
        return;
    }
    if (*pass && strlen(pass) < 5) {
        sys_dialog_status(p->d, _("A passphrase needs 5 characters at least (or none at all)."));
        return;
    }
    int fmt = p->formats ? sx_dropdown_get(p->format) : 0, rounds = atoi(sx_entry_get(p->rounds));
    if (fmt == 0 && (rounds < 1 || rounds > 1000)) {
        sys_dialog_status(p->d, _("The rounds: 1 to 1000 (16 is ssh's default)."));
        return;
    }
    char ra[8];
    char *argv[10];
    int a = 0;
    argv[a++] = "ssh-keygen", argv[a++] = "-p", argv[a++] = "-f", argv[a++] = p->priv;
    if (fmt == 0) {
        snprintf(ra, sizeof ra, "%d", rounds);
        argv[a++] = "-a", argv[a++] = ra;
    } else {
        argv[a++] = "-m", argv[a++] = (char *) FORMAT_ARG[fmt];
    }
    argv[a] = NULL;
    p->job = job_start(argv, p->has_pass ? old : NULL, pass, NULL, pass_done, NULL, p);
    if (!p->job) {
        sys_dialog_status(p->d, _("ssh-keygen didn't start: is OpenSSH installed?"));
        return;
    }
    wipe_entry(p->old), wipe_entry(p->pass), wipe_entry(p->again);
    sx_widget_disable(p->change, 1);
    sys_dialog_status(p->d, _("Changing it …"));
}

static void pass_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void pass_gone(SysDialog *d, void *data)
{
    (void) d;
    Pass *p = data;
    job_cancel(p->job);
    if (PASS == p)
        PASS = NULL;
    free(p);
}

void sshkey_pass_open(const char *pub, void (*done)(const char *pub))
{
    if (PASS) {
        sys_dialog_raise(PASS->d);
        return;
    }
    size_t l = strlen(pub);
    if (l < 5 || strcmp(pub + l - 4, ".pub"))
        return;
    Pass *p = calloc(1, sizeof *p);
    p->done = done;
    snprintf(p->pub, sizeof p->pub, "%s", pub);
    snprintf(p->priv, sizeof p->priv, "%.*s", (int) (l - 4), pub);
    struct stat st;
    if (stat(p->priv, &st) != 0 || !S_ISREG(st.st_mode)) {
        sys_status(_("Its private half isn't next to it: there's no passphrase to change here."));
        free(p);
        return;
    }
    char *argv[] = { "ssh-keygen", "-y", "-P", "", "-f", p->priv, NULL };
    p->has_pass = sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0;  /* the empty one doesn't open it */
    p->fmt = key_format(p->priv);
    /* RSA and ECDSA can be PEM or PKCS8; the others are OpenSSH's own format only */
    char line[200] = "";
    FILE *f = fopen(pub, "r");
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = 0;
        fclose(f);
    }
    p->formats = !strncmp(line, "ssh-rsa ", 8) || !strncmp(line, "ecdsa-sha2-", 11);
    char title[300], name[PATH_MAX];
    tilde(p->priv, name, sizeof name);
    snprintf(title, sizeof title, _("The key: %s"), name);
    p->d = sys_dialog_new(N_("Change passphrase"), "", 600, 480, pass_gone, p);
    if (!p->d) {
        free(p);
        return;
    }
    PASS = p;
    SysForm *fo = sys_dialog_form(p->d);
    SxWindow *win = form_window(fo);
    form_text(fo, title);
    if (p->has_pass) {
        p->old = sx_entry_new(win, "", "");
        sx_entry_secret(p->old, 1);
        form_row(fo, N_("Old passphrase"), p->old);
    } else {
        form_text(fo, _("This key has no passphrase now."));
    }
    p->pass = sx_entry_new(win, "", _("empty: no passphrase"));
    sx_entry_secret(p->pass, 1);
    form_row(fo, N_("New passphrase"), p->pass);
    p->again = sx_entry_new(win, "", "");
    sx_entry_secret(p->again, 1);
    form_row(fo, N_("Again"), p->again);
    form_text(fo, _("Without a passphrase, whoever gets the file can use the key."));
    p->format = sx_dropdown_new(win, FORMATS, 3, p->formats ? p->fmt : 0);
    sx_widget_on_change(p->format, pass_on_format, NULL);
    if (p->formats) {
        form_row(fo, N_("Format"), p->format);
        form_text(fo, _("It's in this format now and stays so, unless you pick another."));
    } else {
        sx_widget_show(p->format, 0);
    }
    form_group(fo, G_ROUNDS);
    p->rounds = sx_entry_new(win, "16", "");
    sx_entry_spin(p->rounds, 1, 1000);
    form_row(fo, N_("Rounds"), p->rounds);
    form_text(fo, _("How slow guessing the passphrase is. 16 is ssh's default."));
    form_group(fo, 0);
    sys_dialog_button(p->d, _("Close"), SX_BUTTON_NORMAL, pass_close);
    p->change = sys_dialog_button(p->d, _("Change"), SX_BUTTON_ACCENT, pass_change);
    pass_show(p);
    sys_dialog_ready(p->d);
    if (p->old)
        sx_window_focus(win, p->old);
}
