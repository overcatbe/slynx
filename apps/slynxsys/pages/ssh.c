/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → SSH: your keys, who may log in here, and what the SSH server allows.
 *
 *   Your keys        every .pub in ~/.ssh: type, comment, fingerprint (ssh-keygen -lf); Copy puts the
 *                    public key on the clipboard (to paste on a server or GitHub). Create new… and
 *                    Change passphrase… are windows of their own (../sshkeygen.c, ssh-keygen on a pty).
 *                    The private halves are never read here.
 *   May log in here  ~/.ssh/authorized_keys, one row per key; Add takes a pasted public key, Remove
 *                    asks with a second click. The file stays yours only (0600).
 *   Logging in from outside   who can reach the SSH server (the firewall's row for its port), how
 *                    one logs in (keys only; keys or password; keys, or password + phone code) and
 *                    whether root may; "Let a new device in" (passwords for 10 minutes); the phone
 *                    code set up (a window: QR code, rescue codes, the first code typed). Read from
 *                    what sshd really uses (sshd_config, the files it includes, first value wins);
 *                    written by slynx-roothelper sshd (../../roothelper/sshd.c, one admin password
 *                    per Apply). The phone code module: ../../totp/. */
#define _GNU_SOURCE
#include "../sys.h"
#include "../fw.h"
#include "../../totp/totp.h"
#include "../sshkeygen.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <pwd.h>
#include <qrencode.h>
#include <sys/timex.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXK 64

typedef struct {
    char file[64];                  /* "github_ed25519.pub" */
    char type[32], comment[160], fp[120];
    char line[1200];                /* the public key, one line */
} Key;

static struct {
    SysForm *form;
    Key keys[MAXK];
    int n_keys, picked_key;
    char auth[MAXK][1200];          /* shown; the file itself is only ever copied (write_auth) */
    char auth_cut[MAXK];            /* that line is longer than auth[] holds: shown cut, never removed here */
    int n_auth, picked_auth;
    char armed[1200];               /* Remove asked once for this line */
    const char *rows_k[MAXK], *rows_a[MAXK];
    char text_k[MAXK][260], text_a[MAXK][260];
    SxWidget *agent_on, *agent_add, *agent_state;
    SxWidget *keys_list, *copy, *keygen, *newpass, *key_fp, *auth_list, *add_entry, *add, *remove, *server[8];
    /* logging in from outside */
    SxWidget *who, *how, *root, *nets, *nets_now, *fw_note, *clock_note, *code_state, *code_set, *code_remove,
        *newdev, *newdev_done, *newdev_state, *how_note;
    int port, fw_there, fw_on, who_was, how_was, root_was, nets_now_wanted, code_have, armed_remove;
    long long newdev_left;
    pid_t job;
    unsigned token;
} P;

static void ssh_path(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s/.ssh/%s", getenv("HOME") ? getenv("HOME") : ".", name);
}

/* "ssh-ed25519 AAAA… comment" → type, comment */
static void split_key(const char *line, char *type, size_t tn, char *comment, size_t cn)
{
    char t[64] = "", body[1100] = "";
    int used = 0;
    sscanf(line, "%63s %1099s %n", t, body, &used);
    snprintf(type, tn, "%.*s", (int) tn - 1, !strncmp(t, "ssh-", 4) ? t + 4 : t);   /* shown */
    snprintf(comment, cn, "%s", used ? line + used : "");
    comment[strcspn(comment, "\r\n")] = 0;
}

static void fingerprint(const char *path, char *out, size_t n)
{
    *out = 0;
    char *argv[] = { "ssh-keygen", "-lf", (char *) path, NULL }, *said = NULL;
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said);
    char bits[16], fp[120];
    if (said && sscanf(said, "%15s %119s", bits, fp) == 2)
        snprintf(out, n, _("%s  (%s bits)"), fp, bits);
    sx_run_free(said);
}

static void read_keys(void)
{
    char pat[1100];
    ssh_path(pat, sizeof pat, "*.pub");
    glob_t g;
    P.n_keys = 0;
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc && P.n_keys < MAXK; i++) {
            FILE *f = fopen(g.gl_pathv[i], "r");
            if (!f)
                continue;
            Key *k = &P.keys[P.n_keys];
            memset(k, 0, sizeof *k);
            if (fgets(k->line, sizeof k->line, f)) {
                k->line[strcspn(k->line, "\r\n")] = 0;
                snprintf(k->file, sizeof k->file, "%s", strrchr(g.gl_pathv[i], '/') + 1);
                split_key(k->line, k->type, sizeof k->type, k->comment, sizeof k->comment);
                fingerprint(g.gl_pathv[i], k->fp, sizeof k->fp);
                P.n_keys++;
            }
            fclose(f);
        }
        globfree(&g);
    }
    for (int i = 0; i < P.n_keys; i++) {
        Key *k = &P.keys[i];
        snprintf(P.text_k[i], sizeof P.text_k[0], "%.*s\t%s\t%s", (int) (strlen(k->file) - 4), k->file, k->type,
                 k->comment);
        P.rows_k[i] = P.text_k[i];
    }
    if (P.picked_key >= P.n_keys)
        P.picked_key = -1;
    sx_list_set_items(P.keys_list, P.rows_k, P.n_keys, P.picked_key);
}

static void read_auth(void)
{
    char p[1100];
    ssh_path(p, sizeof p, "authorized_keys");
    P.n_auth = 0;
    FILE *f = fopen(p, "r");
    if (f) {
        char *l = NULL;
        size_t cap = 0;
        while (P.n_auth < MAXK && getline(&l, &cap, f) >= 0) {
            l[strcspn(l, "\r\n")] = 0;
            const char *s = l;
            while (isspace((unsigned char) *s))
                s++;
            if (!*s || *s == '#')
                continue;
            P.auth_cut[P.n_auth] = strlen(s) >= sizeof P.auth[0];
            snprintf(P.auth[P.n_auth++], sizeof P.auth[0], "%s", s);
        }
        free(l);
        fclose(f);
    }
    for (int i = 0; i < P.n_auth; i++) {
        char type[32], comment[160];
        /* options in front ("from=… ssh-ed25519 …"): the key starts at "ssh-" or "ecdsa-" */
        const char *k = strstr(P.auth[i], "ssh-");
        if (!k)
            k = strstr(P.auth[i], "ecdsa-");
        split_key(k ? k : P.auth[i], type, sizeof type, comment, sizeof comment);
        snprintf(P.text_a[i], sizeof P.text_a[0], "%s\t%s\t%s", *comment ? comment : _("(no name)"), type,
                 k && k != P.auth[i] ? _("with options") : "");
        P.rows_a[i] = P.text_a[i];
    }
    if (P.picked_auth >= P.n_auth)
        P.picked_auth = -1;
    sx_list_set_items(P.auth_list, P.rows_a, P.n_auth, P.picked_auth);
    sx_widget_disable(P.remove, P.picked_auth < 0);
}

/* the file copied byte for byte (any length, any number of keys, comments where they were), with
 * the one line `removed` left out (its first exact match) and `added` put at the end; either may
 * be NULL. Security review: it used to be rebuilt from the shown list, read in 1200-byte pieces, so
 * a longer line came back as two, and options in front (command="…", from="…") could end up
 * on one line and the bare key, unrestricted, on the next; keys after the 64th were dropped */
static int write_auth(const char *removed, const char *added)
{
    char p[1100], tmp[1200];
    ssh_path(p, sizeof p, "authorized_keys");
    snprintf(tmp, sizeof tmp, "%s.slynx-XXXXXX", p);
    char dir[1100];
    ssh_path(dir, sizeof dir, "");
    mkdir(dir, 0700);
    int fd = mkostemp(tmp, O_CLOEXEC);  /* 0600, a name of its own */
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0) {
            close(fd);
            unlink(tmp);
        }
        return 0;
    }
    FILE *old = fopen(p, "r");
    int gone = 0, ends_nl = 1;
    if (old) {
        char *l = NULL;
        size_t cap = 0;
        ssize_t len;
        while ((len = getline(&l, &cap, old)) >= 0) {
            if (removed && !gone) {
                char *c = strdup(l);
                c[strcspn(c, "\r\n")] = 0;
                const char *s = c;
                while (isspace((unsigned char) *s))
                    s++;
                gone = !strcmp(s, removed);
                free(c);
                if (gone)
                    continue;
            }
            fwrite(l, 1, (size_t) len, f);
            ends_nl = len > 0 && l[len - 1] == '\n';
        }
        free(l);
        fclose(old);
    }
    if (added)
        fprintf(f, "%s%s\n", ends_nl ? "" : "\n", added);
    int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    ok = ok && rename(tmp, p) == 0;
    if (!ok)
        unlink(tmp);
    return ok;
}

/* ---- the server's settings ---- */
static const struct { const char *key, *def, *risky, *say; } SRV[] = {
    /* TRANSLATORS: the port the SSH server listens on */
    { "Port", "22", NULL, N_("Port") },
    { "ListenAddress", N_("every address"), NULL, N_("Listens on") },
    { "PermitRootLogin", "prohibit-password", "yes", N_("Root may log in") },
    { "PasswordAuthentication", "yes", "yes", N_("Passwords allowed") },
    { "KbdInteractiveAuthentication", "yes", NULL, N_("Keyboard-interactive") },
    { "PubkeyAuthentication", "yes", NULL, N_("Keys allowed") },
};
#define N_SRV (int) (sizeof SRV / sizeof SRV[0])

/* the first value wins in sshd_config, Include files in their place */
static void scan(const char *path, char vals[][120], int depth)
{
    FILE *f = fopen(path, "r");
    if (!f || depth > 3) {
        if (f)
            fclose(f);
        return;
    }
    char l[600];
    while (fgets(l, sizeof l, f)) {
        char k[64], v[400];
        if (sscanf(l, " %63s %399[^\n#]", k, v) != 2 || k[0] == '#')
            continue;
        if (!strcasecmp(k, "Match"))
            break;                      /* from here on: only for some users or hosts */
        if (!strcasecmp(k, "Include")) {
            char pat[600];
            snprintf(pat, sizeof pat, v[0] == '/' ? "%s" : "/etc/ssh/%s", v);
            pat[strcspn(pat, " \t")] = 0;
            glob_t g;
            if (glob(pat, 0, NULL, &g) == 0) {
                for (size_t i = 0; i < g.gl_pathc; i++)
                    scan(g.gl_pathv[i], vals, depth + 1);
                globfree(&g);
            }
            continue;
        }
        for (int i = 0; i < N_SRV; i++)
            if (!strcasecmp(k, SRV[i].key) && !vals[i][0]) {
                size_t n = strlen(v);
                while (n && isspace((unsigned char) v[n - 1]))
                    v[--n] = 0;
                snprintf(vals[i], 120, "%.119s", v);
            }
    }
    fclose(f);
}

static char SRV_NOW[N_SRV][120];     /* what sshd uses now ("" = its default) */
#define N_SRV_SHOWN 2               /* Port, Listens on: shown as they are; the rest are the choices */

static void read_server(void)
{
    char vals[N_SRV][120];
    memset(vals, 0, sizeof vals);
    scan("/etc/ssh/sshd_config", vals, 0);
    memcpy(SRV_NOW, vals, sizeof vals);
    P.port = vals[0][0] ? atoi(vals[0]) : 22;
    if (P.port < 1 || P.port > 65535)
        P.port = 22;
    for (int i = 0; i < N_SRV_SHOWN; i++) {
        const char *v = vals[i][0] ? vals[i] : SRV[i].def;
        /* the defaults are sshd's own words, but "every address" is ours */
        const char *shown = !vals[i][0] && !strcmp(SRV[i].key, "ListenAddress") ? _(SRV[i].def) : v;
        char s[300];
        snprintf(s, sizeof s, "%.*s%s%s", (int) sizeof s - 60, shown, vals[i][0] ? "" : _("   (the default)"),
                 SRV[i].risky && !strcasecmp(v, SRV[i].risky) ? "   (!)" : "");
        sx_label_set(P.server[i], s);
    }
}

static void on_pick_key(SxWidget *w, void *data)
{
    (void) data;
    P.picked_key = sx_list_get(w);
    int ok = P.picked_key >= 0 && P.picked_key < P.n_keys;
    sx_widget_disable(P.copy, !ok);
    sx_widget_disable(P.newpass, !ok);
    sx_label_set(P.key_fp, ok ? P.keys[P.picked_key].fp : "");
}

static void on_copy(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (P.picked_key < 0 || P.picked_key >= P.n_keys)
        return;
    sx_clip_set(form_window(P.form)->app, P.keys[P.picked_key].line, 0);
    sys_status(_("The public key is on the clipboard: paste it where it should let you in."));
}

/* a key made or changed (sshkey_*_open): the list again, that one picked; only while this page is up */
static void key_made(const char *pub)
{
    if (!sys_form_is(P.form, P.token))
        return;
    const char *name = strrchr(pub, '/');
    name = name ? name + 1 : pub;
    read_keys();
    for (int i = 0; i < P.n_keys; i++)
        if (!strcmp(P.keys[i].file, name)) {
            P.picked_key = i;
            sx_list_set_items(P.keys_list, P.rows_k, P.n_keys, i);
            on_pick_key(P.keys_list, NULL);
            break;
        }
}

static void on_keygen(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sshkey_new_open(key_made);
}

static void on_newpass(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (P.picked_key < 0 || P.picked_key >= P.n_keys)
        return;
    char p[1100];
    ssh_path(p, sizeof p, P.keys[P.picked_key].file);
    sshkey_pass_open(p, key_made);
}

static void on_pick_auth(SxWidget *w, void *data)
{
    (void) data;
    P.picked_auth = sx_list_get(w);
    P.armed[0] = 0;
    sx_button_set_text(P.remove, _("Remove"));
    sx_widget_disable(P.remove, P.picked_auth < 0);
}

static void on_remove(SxWidget *w, void *data)
{
    (void) w; (void) data;
    int i = P.picked_auth;
    if (i < 0 || i >= P.n_auth)
        return;
    if (strcmp(P.armed, P.auth[i])) {
        snprintf(P.armed, sizeof P.armed, "%s", P.auth[i]);
        sx_button_set_text(P.remove, _("Remove it?"));
        sys_status(_("That key can't log in here any more once it's removed. Click again to remove it."));
        return;
    }
    P.armed[0] = 0;
    sx_button_set_text(P.remove, _("Remove"));
    if (P.auth_cut[i]) {                /* shown cut: it can't be matched exactly, so not here */
        sys_status(_("That line is too long to remove here: open ~/.ssh/authorized_keys in an editor."));
        return;
    }
    sys_status(write_auth(P.auth[i], NULL) ? _("Removed.") : _("Couldn't write ~/.ssh/authorized_keys."));
    P.picked_auth = -1;
    read_auth();
}

/* the key's code stands in the line as a word of its own, not as a part of a longer one */
static int has_key(const char *line, const char *body)
{
    size_t n = strlen(body);
    for (const char *p = line; (p = strstr(p, body)); p++)
        if ((p == line || isspace((unsigned char) p[-1])) && (!p[n] || isspace((unsigned char) p[n])))
            return 1;
    return 0;
}

static void on_add(SxWidget *w, void *data)
{
    (void) w; (void) data;
    const char *k = sx_entry_get(P.add_entry);
    while (isspace((unsigned char) *k))
        k++;
    char t[64] = "", body[1100] = "";
    if (sscanf(k, "%63s %1099s", t, body) != 2 || (strncmp(t, "ssh-", 4) && strncmp(t, "ecdsa-", 6) &&
                                                   strncmp(t, "sk-", 3)) || strlen(body) < 40) {
        sys_status(_("That isn't a public key: it starts with ssh-ed25519 (or ssh-rsa, ecdsa-…) and a long code."));
        return;
    }
    if (strchr(k, '\n') || strchr(k, '\r'))
        return;
    for (int i = 0; i < P.n_auth; i++)
        if (has_key(P.auth[i], body)) {
            sys_status(_("That key may log in here already."));
            return;
        }
    sys_status(write_auth(NULL, k) ? _("Added: that key may log in here now.") : _("Couldn't write ~/.ssh/authorized_keys."));
    sx_entry_set(P.add_entry, "");
    read_auth();
}

/* ---- logging in from outside ---- */
static const char *const WHO_NAMES[] = { N_("Nobody"), N_("Your network"), N_("Everyone") };
static const char *const WHO_WORD[] = { "nobody", "lan", "all" };
static const char *const HOW_NAMES[] = { N_("Keys only"), N_("Keys or password"), N_("Keys, or password + phone code") };
static const char *const HOW_WORD[] = { "keys", "password", "code" };
static const char *const ROOT_NAMES[] = { N_("No"), N_("With a key only") };
static Fw FW_NOW;

/* what sshd uses for key ("" read: its default) */
static const char *srv(const char *key, const char *dflt)
{
    for (int i = 0; i < N_SRV; i++)
        if (!strcasecmp(SRV[i].key, key))
            return SRV_NOW[i][0] ? SRV_NOW[i] : dflt;
    return dflt;
}

/* /etc/pam.d/sshd asks for our phone code (a line naming the module, not a comment) */
static int pam_has_code(void)
{
    FILE *f = fopen("/etc/pam.d/sshd", "r");
    char l[600];
    int has = 0;
    while (f && fgets(l, sizeof l, f))
        if (l[strspn(l, " \t")] != '#' && strstr(l, "/pam_slynx_totp.so"))
            has = 1;
    if (f)
        fclose(f);
    return has;
}

static const char *me(void)
{
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_name : "";
}

/* the folder lets anyone see whether a name is there (0711), nothing more */
static int code_there(void)
{
    char p[300];
    struct stat st;
    snprintf(p, sizeof p, TOTP_DIR "/%s", me());
    return totp_name_ok(me()) && stat(p, &st) == 0;
}

static int clock_synced(void)
{
    struct timex tx = { 0 };
    return ntp_adjtime(&tx) != TIME_ERROR;
}

/* the new device's window: how many seconds it's open yet; 0 closed, -1 its time is over, but it's still there
 * (what closes it was killed). Counted since the computer started: a clock nobody sets */
static long long newdev_left(void)
{
    FILE *f = fopen("/run/slynx-sshd/new-device.conf", "r");
    if (!f)
        return 0;
    long long until = 0, boot = 0;
    struct timespec t = { 0 };
    int got = fscanf(f, "# slynx: \"Let a new device in\", until %lld boot %lld", &until, &boot);
    fclose(f);
    clock_gettime(CLOCK_BOOTTIME, &t);
    long long left = got == 2 ? boot - (long long) t.tv_sec : until - (long long) time(NULL);
    return left > 0 ? left : left > -15 ? 1 : -1;       /* it looks every five seconds */
}

static void show_login(void)
{
    int how = sx_dropdown_get(P.how);
    char s[600];
    if (P.fw_there) {
        int k = snprintf(s, sizeof s, "%s", _("Your network: "));
        for (int i = 0; i < FW_NOW.n4 + FW_NOW.n6 && k < (int) sizeof s - 80; i++)
            k += snprintf(s + k, sizeof s - (size_t) k, "%s%s", i ? ", " : "",
                          i < FW_NOW.n4 ? FW_NOW.nets4[i] : FW_NOW.nets6[i - FW_NOW.n4]);
        if (!FW_NOW.n4 && !FW_NOW.n6)
            snprintf(s + k, sizeof s - (size_t) k, "%s", _("none yet"));
        if (P.nets_now_wanted)
            snprintf(s + strlen(s), sizeof s - strlen(s), "%s", _("   (taken anew when you Apply)"));
        sx_label_set(P.nets, s);
    } else {
        sx_label_set(P.nets, "");
    }
    sx_label_set(P.fw_note, !P.fw_there ? _("The firewall isn't set up: everyone on the network can reach SSH "
                                            "(Security → Firewall).")
                            : !P.fw_on ? _("The firewall is off: everyone on the network can reach SSH.") : "");
    sx_widget_disable(P.who, !P.fw_there);
    sx_widget_disable(P.nets_now, !P.fw_there);
    snprintf(s, sizeof s, "%s%s", how == 1 ? _("Open to password guessing") : "",
             !strcasecmp(srv("PermitRootLogin", "prohibit-password"), "yes")
                 ? _("  Root may log in with a password now: choose and Apply.") : "");
    sx_label_set(P.how_note, s);
    sx_label_set(P.clock_note, how == 2 && !clock_synced()
                                   ? _("This computer's clock isn't kept right (no NTP): phone codes need the right time.")
                                   : "");
    sx_label_set(P.code_state, P.code_have ? _("Set up for you.") : _("Not set up."));
    sx_button_set_text(P.code_set, P.code_have ? _("Set up again…") : _("Set up…"));
    sx_widget_disable(P.code_remove, !P.code_have);
    /* the new device: only while keys only is what sshd uses (with a password allowed, it's not needed) */
    int keys_now = P.how_was == 0 && how == 0;
    sx_widget_disable(P.newdev, !keys_now || P.newdev_left || P.job);
    sx_widget_show(P.newdev_done, P.newdev_left != 0);
    if (P.newdev_left < 0) {
        sx_label_set(P.newdev_state, _("The 10 minutes are over, but it's still open: please close it."));
    } else if (P.newdev_left) {
        snprintf(s, sizeof s, _("Open: passwords work for %lld:%02lld more."), P.newdev_left / 60, P.newdev_left % 60);
        sx_label_set(P.newdev_state, s);
    } else {
        sx_label_set(P.newdev_state, keys_now ? _("A new computer can copy its key here (ssh-copy-id) with your password.")
                                     : how == 0 ? _("Apply “Keys only” first.")
                                                : _("Only needed with “Keys only”."));
    }
    sx_window_relayout(form_window(P.form));
}

static void tick(SysForm *f)
{
    if (!sys_form_is(f, P.token))
        return;
    P.newdev_left = newdev_left();
    show_login();
    if (P.newdev_left)
        form_after(f, 1000, tick);
}

static void load_login(void)
{
    P.code_have = code_there();
    P.fw_there = fw_read(&FW_NOW, FW_CONF);
    P.fw_on = FW_NOW.on;
    P.who_was = P.fw_there ? fw_who(&FW_NOW, 1, P.port) : FW_ALL;
    const char *pw = srv("PasswordAuthentication", "yes"), *kb = srv("KbdInteractiveAuthentication", "yes");
    P.how_was = pam_has_code() && !strcasecmp(kb, "yes") && strcasecmp(pw, "yes") ? 2
                : !strcasecmp(pw, "yes") || !strcasecmp(kb, "yes")            ? 1 : 0;
    P.root_was = strcasecmp(srv("PermitRootLogin", "prohibit-password"), "no") ? 1 : 0;
    sx_dropdown_set(P.who, P.who_was);
    sx_dropdown_set(P.how, P.how_was);
    sx_dropdown_set(P.root, P.root_was);
    P.nets_now_wanted = 0;
    P.newdev_left = newdev_left();
    if (P.newdev_left)
        form_after(P.form, 1000, tick);
    show_login();
}

static void login_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    P.job = 0;
    char m[400];
    sys_root_said(code, out, _("Done"), _("Not done"), m, sizeof m);
    sys_status(m);
    if (sys_form_is(P.form, P.token)) {
        read_server();
        load_login();
    }
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    if (P.job) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    int how = sx_dropdown_get(P.how), who = sx_dropdown_get(P.who), root = sx_dropdown_get(P.root);
    if (how == 0 && P.n_auth == 0) {
        snprintf(msg, (size_t) len, "%s", _("“Keys only” needs a key under “May log in here” first: otherwise nobody could log in."));
        return 0;
    }
    if (how == 2 && !P.code_have) {
        snprintf(msg, (size_t) len, "%s", _("Set up your phone code first (below)."));
        return 0;
    }
    char in[256];
    int k = snprintf(in, sizeof in, "login %s\nroot %s\n", HOW_WORD[how], root ? "key" : "no");
    if (P.fw_there && (who != P.who_was || P.nets_now_wanted))
        k += snprintf(in + k, sizeof in - (size_t) k, "port %d\nreach %s\n%s", P.port, WHO_WORD[who],
                      P.nets_now_wanted ? "nets now\n" : "");
    const char *args[] = { "sshd", "apply", NULL };
    P.job = sys_root(args, in, login_done, NULL);
    if (P.job < 0) {
        P.job = 0;
        snprintf(msg, (size_t) len, "%s", _("slynx-roothelper couldn't be started."));
        return 0;
    }
    snprintf(msg, (size_t) len, "%s", _("Applying … (root password needed)"));
    return 1;
}

static void on_login_change(SxWidget *w, void *d)
{
    (void) w; (void) d;
    form_changed(P.form);
    show_login();
}

static void on_nets_now(SxWidget *w, void *d)
{
    (void) w; (void) d;
    P.nets_now_wanted = 1;
    form_changed(P.form);
    show_login();
}

static void root_job(const char *a2, const char *a3)
{
    if (P.job)
        return;
    const char *args[] = { "sshd", a2, a3, NULL };
    P.job = sys_root(args, NULL, login_done, NULL);
    if (P.job < 0)
        P.job = 0;
    else
        sys_status(_("Root password needed …"));
}

static void on_newdev(SxWidget *w, void *d)
{
    (void) w; (void) d;
    root_job("new-device", "on");
}

static void on_newdev_done(SxWidget *w, void *d)
{
    (void) w; (void) d;
    root_job("new-device", "off");
}

/* -- the phone code's window: the QR code drawn from memory (the secret never in a file of ours) -- */
typedef struct {
    SxWidget base;                  /* first: the window frees it as an SxWidget */
    int n;                          /* modules per side */
    unsigned char *dark;
    SxImage *img;
    int cell;
} Qr;

static void qr_size(SxWidget *w, int *width, int *height)
{
    Qr *q = (Qr *) w;
    *width = *height = (q->n + 8) * sx_pt(w->win->app, 3.75);
}

static void qr_paint(SxWidget *w, SxCanvas *c)
{
    Qr *q = (Qr *) w;
    int total = q->n + 8;           /* 4 modules of quiet white all round */
    int cell = (w->w < w->h ? w->w : w->h) / total;
    if (cell < 1)
        return;
    if (!q->img || q->cell != cell) {
        if (q->img)
            sx_image_free(q->img);
        int side = total * cell;
        uint32_t *px = malloc((size_t) side * (size_t) side * 4);
        if (!px)
            return;
        for (int y = 0; y < side; y++)
            for (int x = 0; x < side; x++) {
                int mx = x / cell - 4, my = y / cell - 4;
                int on = mx >= 0 && my >= 0 && mx < q->n && my < q->n && q->dark[my * q->n + mx];
                px[(size_t) y * (size_t) side + (size_t) x] = on ? 0xff000000u : 0xffffffffu;
            }
        q->img = sx_image_new(w->win->app, px, side, side);
        explicit_bzero(px, (size_t) side * (size_t) side * 4);
        free(px);
        q->cell = cell;
    }
    int side = total * cell;
    if (q->img)
        sx_image_draw(c, q->img, w->x + (w->w - side) / 2, w->y, side, side);
}

static void qr_destroy(SxWidget *w)
{
    Qr *q = (Qr *) w;
    if (q->dark) {
        explicit_bzero(q->dark, (size_t) q->n * (size_t) q->n);
        free(q->dark);
    }
    if (q->img)
        sx_image_free(q->img);
}

static const SxClass QR = { .name = "qr", .paint = qr_paint, .size = qr_size, .destroy = qr_destroy };

static SxWidget *qr_new(SxWindow *win, const char *text)
{
    QRcode *code = QRcode_encodeString(text, 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!code)
        return NULL;
    Qr *q = calloc(1, sizeof *q);
    q->n = code->width;
    q->dark = malloc((size_t) q->n * (size_t) q->n);
    for (int i = 0; i < q->n * q->n; i++)
        q->dark[i] = code->data[i] & 1;
    explicit_bzero(code->data, (size_t) code->width * (size_t) code->width);
    QRcode_free(code);
    q->base.cls = &QR;
    q->base.visible = 1;
    sx_window_add(win, &q->base);
    return &q->base;
}

static struct {
    SysDialog *d;
    SxWidget *entry, *confirm;
    pid_t job;
} C;

static void code_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    C.d = NULL;
    C.entry = C.confirm = NULL;
}

static void confirm_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    C.job = 0;
    if (code == 0) {
        sys_status(_("Your phone code is set up. Choose “Keys, or password + phone code” and Apply to use it."));
        if (C.d)
            sys_dialog_close(C.d);
    } else if (C.d) {
        char m[400];
        if (code == 1)                  /* the helper said no: the code (its words are for the log) */
            snprintf(m, sizeof m, "%s", _("That code isn't right: wait for the next one."));
        else
            sys_root_said(code, out, _("Done"), _("Not set up"), m, sizeof m);
        sys_dialog_status(C.d, m);
        sx_widget_disable(C.confirm, 0);
    }
    if (sys_form_is(P.form, P.token))
        load_login();
}

static void on_confirm(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char code[16];
    size_t n = 0;
    for (const char *p = C.entry ? sx_entry_get(C.entry) : ""; *p && n < sizeof code - 1; p++)
        if (*p >= '0' && *p <= '9')
            code[n++] = *p;
    code[n] = 0;
    if (n != 6) {
        sys_dialog_status(C.d, _("The code is the 6 digits the app shows now."));
        return;
    }
    const char *args[] = { "sshd", "code-confirm", code, NULL };
    C.job = sys_root(args, NULL, confirm_done, NULL);
    if (C.job < 0)
        C.job = 0;
    else
        sx_widget_disable(C.confirm, 1);
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (C.d)
        sys_dialog_close(C.d);
}

/* code-new said "user U", "secret S" and five "rescue N": the window that shows them */
static void code_new_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    P.job = 0;
    char user[64] = "", secret[128] = "", rescue[TOTP_RESCUE][16];
    int nr = 0;
    const char *l = out;
    while (l && *l) {
        char k[16], v[128];
        if (sscanf(l, "%15s %127s", k, v) == 2) {
            if (!strcmp(k, "user")) {
                if (!sx_fits(user, "%s", v))        /* a cut name is another account */
                    *user = 0;
            } else if (!strcmp(k, "secret"))
                snprintf(secret, sizeof secret, "%s", v);
            else if (!strcmp(k, "rescue") && nr < TOTP_RESCUE && strlen(v) == 8)
                snprintf(rescue[nr++], sizeof rescue[0], "%.4s-%.4s", v, v + 4);
        }
        l = strchr(l, '\n');
        l = l ? l + 1 : NULL;
    }
    if (code != 0 || !*secret || !totp_name_ok(user) || nr != TOTP_RESCUE) {
        char m[400];
        sys_root_said(code, out, _("Done"), _("No phone code made"), m, sizeof m);
        sys_status(m);
        explicit_bzero(secret, sizeof secret);
        return;
    }
    char host[64] = "", uri[400], grouped[160], codes[200];
    gethostname(host, sizeof host - 1);
    for (char *h = host; *h; h++)   /* the name in the app's list: letters, digits, . and - only */
        if (!((*h >= 'a' && *h <= 'z') || (*h >= 'A' && *h <= 'Z') || (*h >= '0' && *h <= '9') || *h == '.' || *h == '-'))
            *h = '-';
    snprintf(uri, sizeof uri, "otpauth://totp/slynx:%s@%s?secret=%s&issuer=slynx&algorithm=SHA1&digits=6&period=30",
             user, host, secret);
    size_t g = 0;
    for (size_t i = 0; secret[i] && g < sizeof grouped - 2; i++) {
        if (i && i % 4 == 0)
            grouped[g++] = ' ';
        grouped[g++] = secret[i];
    }
    grouped[g] = 0;
    int k = 0;
    for (int i = 0; i < nr; i++)
        k += snprintf(codes + k, sizeof codes - (size_t) k, "%s%s", i ? "    " : "", rescue[i]);
    if (C.d)
        sys_dialog_close(C.d);
    C.d = sys_dialog_new(N_("Phone code"), _("For SSH logins with a password: the password and the code from your phone."),
                         450, 570, code_gone, NULL);
    SysForm *f = sys_dialog_form(C.d);
    SxWindow *win = form_window(f);
    form_text(f, _("1. Scan with your authenticator app"));
    SxWidget *qr = qr_new(win, uri);
    if (qr)
        form_tall(f, qr, 0);
    char s[400];
    snprintf(s, sizeof s, _("Can't scan it? Type this key into the app instead (time-based): %s"), grouped);
    form_text(f, s);
    form_text(f, _("2. Write down the rescue codes, each works once"));
    SxWidget *rc = sx_label_new(win, codes, SX_LABEL_NORMAL);
    form_wide(f, rc);
    form_text(f, _("3. Code from the app"));
    C.entry = sx_entry_new(win, "", _("6 digits"));
    form_wide(f, C.entry);
    sys_dialog_button(C.d, _("Cancel"), SX_BUTTON_NORMAL, on_cancel);
    C.confirm = sys_dialog_button(C.d, _("Confirm"), SX_BUTTON_ACCENT, on_confirm);
    sys_dialog_ready(C.d);
    sx_window_focus(win, C.entry);
    explicit_bzero(secret, sizeof secret);
    explicit_bzero(uri, sizeof uri);
    explicit_bzero(grouped, sizeof grouped);
    explicit_bzero(codes, sizeof codes);
    explicit_bzero(rescue, sizeof rescue);
}

static void on_code_set(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (C.d) {
        sys_dialog_raise(C.d);
        return;
    }
    if (P.job)
        return;
    const char *args[] = { "sshd", "code-new", NULL };
    P.job = sys_root(args, NULL, code_new_done, NULL);
    if (P.job < 0)
        P.job = 0;
    else
        sys_status(_("Root password needed …"));
}

static void on_code_remove(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!P.armed_remove) {
        P.armed_remove = 1;
        sx_button_set_text(P.code_remove, _("Remove it?"));
        sys_status(P.how_was == 2 ? _("Without it, your password logins over SSH stop working (keys still do). Click again to remove it.")
                                  : _("Click again to remove your phone code."));
        return;
    }
    P.armed_remove = 0;
    sx_button_set_text(P.code_remove, _("Remove"));
    root_job("code-remove", NULL);
}

/* ---- the agent: started with the session (tools/slynx-session reads ~/.config/slynx/ssh), and
 * keys into it on first use: one line of ours at the top of ~/.ssh/config, before any Host (there it
 * counts for every machine; ssh takes the first value it finds) ---- */
#define ADD_MARK "# slynxsys: keys go into the agent the first time they're used"

/* ~/.ssh/config: 1 our line is there, 2 your own AddKeysToAgent (left alone), 0 neither */
static int add_keys_state(void)
{
    char p[1100], l[600];
    ssh_path(p, sizeof p, "config");
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int st = 0, ours = 0;
    while (fgets(l, sizeof l, f)) {
        const char *s = l;
        while (isspace((unsigned char) *s))
            s++;
        if (!strncmp(s, ADD_MARK, strlen(ADD_MARK))) {
            ours = 1;
            continue;
        }
        if (!strncasecmp(s, "AddKeysToAgent", 14) && (isspace((unsigned char) s[14]) || s[14] == '='))
            st = ours ? 1 : 2;
        ours = 0;
    }
    fclose(f);
    return st;
}

/* our line in (on) or out (off): written as a new file and renamed over, its mode kept (a config
 * kept as a link: its target) */
static int add_keys_write(int on)
{
    char dir[1100], path[1100], real[PATH_MAX], tmp[PATH_MAX + 8];
    ssh_path(dir, sizeof dir, "");
    mkdir(dir, 0700);
    ssh_path(path, sizeof path, "config");
    if (!realpath(path, real))
        snprintf(real, sizeof real, "%s", path);
    snprintf(tmp, sizeof tmp, "%s.new", real);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    FILE *out = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!out) {
        if (fd >= 0)
            close(fd);
        return 0;
    }
    if (on)
        fprintf(out, "%s\nAddKeysToAgent yes\n\n", ADD_MARK);
    FILE *in = fopen(real, "r");
    char l[4096];
    int skip = 0;
    while (in && fgets(l, sizeof l, in)) {
        const char *s = l;
        while (isspace((unsigned char) *s))
            s++;
        if (!strncmp(s, ADD_MARK, strlen(ADD_MARK))) {
            skip = 2;                   /* ours: the mark, its line, the blank line after */
            continue;
        }
        if (skip == 2 && !strncasecmp(s, "AddKeysToAgent", 14)) {
            skip = 1;
            continue;
        }
        if (skip == 1 && !*s) {
            skip = 0;
            continue;
        }
        skip = 0;
        fputs(l, out);
    }
    struct stat st;
    if (in) {
        if (fstat(fileno(in), &st) == 0)
            fchmod(fileno(out), st.st_mode & 07777);
        fclose(in);
    }
    int ok = fflush(out) == 0 && fsync(fileno(out)) == 0;
    ok &= fclose(out) == 0;
    ok = ok && rename(tmp, real) == 0;
    if (!ok)
        unlink(tmp);
    return ok;
}

static void show_agent(void)
{
    const char *sock = getenv("SSH_AUTH_SOCK");
    char s[300];
    if (sock && *sock) {
        char *argv[] = { "ssh-add", "-l", NULL }, *said = NULL;
        int code = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said);
        int n = 0;
        for (const char *c = said ? said : ""; code == 0 && *c; c++)
            n += *c == '\n';
        sx_run_free(said);
        if (code == 0 || code == 1)     /* 1: it runs, with no keys in it */
            snprintf(s, sizeof s, n == 1 ? _("An agent runs now, with 1 key in it.") : _("An agent runs now, with %d keys in it."), n);
        else
            snprintf(s, sizeof s, "%s", _("An agent is set for this session, but it doesn't answer."));
    } else {
        snprintf(s, sizeof s, "%s", _("No agent runs in this session now."));
    }
    sx_label_set(P.agent_state, s);
    sx_check_set(P.agent_on, sx_setting_bool("ssh", "agent", 0));
    int add = add_keys_state();
    sx_check_set(P.agent_add, add != 0);
    sx_widget_disable(P.agent_add, add == 2);
    if (add == 2)
        sx_check_set_text(P.agent_add, _("Add keys to it on first use (set by you in ~/.ssh/config)"));
}

static void on_agent_on(SxWidget *w, void *data)
{
    (void) data;
    int on = sx_check_get(w);
    sx_setting_put("ssh", "agent", on ? "yes" : "no");
    if (!sx_settings_save(form_window(P.form)->app, "ssh")) {
        sys_status(_("Couldn't save it."));
        return;
    }
    sys_status(on ? _("From your next login on, an ssh-agent starts with the session.")
                  : _("From your next login on, no ssh-agent starts with the session."));
}

static void on_agent_add(SxWidget *w, void *data)
{
    (void) data;
    int on = sx_check_get(w);
    if (add_keys_state() == 2)
        return;
    if (!add_keys_write(on)) {
        sys_status(_("Couldn't write ~/.ssh/config."));
        show_agent();
        return;
    }
    sys_status(on ? _("A key goes into the agent the first time ssh uses it: one passphrase per login.")
                  : _("Keys go into the agent only when you add them."));
}

static void load(SysForm *f)
{
    (void) f;
    show_agent();
    read_keys();
    read_auth();
    read_server();
    load_login();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.picked_key = P.picked_auth = -1;
    form_full_width(f);

    form_heading(f, N_("Your keys"));
    P.keys_list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.keys_list, on_pick_key, NULL);
    form_fill(f, P.keys_list, 90, 0);
    P.key_fp = sx_label_new(win, "", SX_LABEL_DIM);
    P.copy = sx_button_new(win, _("Copy public key"), SX_BUTTON_NORMAL);
    sx_widget_disable(P.copy, 1);
    sx_widget_on_change(P.copy, on_copy, NULL);
    SxWidget *kr[] = { P.copy };
    form_item(f, P.key_fp, kr, 1);
    P.keygen = sx_button_new(win, _("Create new…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.keygen, on_keygen, NULL);
    P.newpass = sx_button_new(win, _("Change passphrase…"), SX_BUTTON_NORMAL);
    sx_widget_disable(P.newpass, 1);
    sx_widget_on_change(P.newpass, on_newpass, NULL);
    SxWidget *gr[] = { P.keygen, P.newpass };
    form_line_left(f, gr, 2);

    form_heading(f, N_("The agent"));
    form_text(f, _("Passphrase once per login"));
    P.agent_on = sx_toggle_new(win, _("Start ssh-agent at login"), 0);
    sx_widget_on_change(P.agent_on, on_agent_on, NULL);
    form_wide(f, P.agent_on);
    form_slynx_only(f);                 /* tools/slynx-session starts it */
    P.agent_add = sx_toggle_new(win, _("Add keys to it on first use"), 0);
    sx_widget_on_change(P.agent_add, on_agent_add, NULL);
    form_wide(f, P.agent_add);
    P.agent_state = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.agent_state);

    form_column(f, 1);                  /* your keys left; who may come in, and the server, right */
    form_heading(f, N_("May log in here"));
    P.auth_list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.auth_list, on_pick_auth, NULL);
    form_fill(f, P.auth_list, 67.5, 0);
    P.add_entry = sx_entry_new(win, "", _("Paste a public key (ssh-ed25519 AAAA… name)"));
    P.add = sx_button_new(win, _("Add"), SX_BUTTON_NORMAL);
    P.remove = sx_button_new(win, _("Remove"), SX_BUTTON_DANGER);
    sx_widget_disable(P.remove, 1);
    sx_widget_on_change(P.add, on_add, NULL);
    sx_widget_on_change(P.remove, on_remove, NULL);
    SxWidget *ar[] = { P.add, P.remove };
    form_item(f, P.add_entry, ar, 2);

    form_heading(f, N_("Logging in from outside"));
    for (int i = 0; i < N_SRV_SHOWN; i++) {
        P.server[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_row(f, SRV[i].say, P.server[i]);
    }
    P.who = sx_dropdown_new(win, WHO_NAMES, 3, 0);
    sx_widget_on_change(P.who, on_login_change, NULL);
    form_row(f, N_("Access"), P.who);
    P.nets = sx_para_new(win, "", SX_LABEL_DIM);     /* its own line: the list can be long (IPv6) */
    form_wide(f, P.nets);
    P.nets_now = sx_button_new(win, _("Use the network I'm on now"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.nets_now, on_nets_now, NULL);
    SxWidget *nr[] = { P.nets_now };
    form_line_left(f, nr, 1);
    P.fw_note = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.fw_note);
    P.how = sx_dropdown_new(win, HOW_NAMES, 3, 0);
    sx_widget_on_change(P.how, on_login_change, NULL);
    form_row(f, N_("How"), P.how);
    P.how_note = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.how_note);
    P.root = sx_dropdown_new(win, ROOT_NAMES, 2, 0);
    sx_widget_on_change(P.root, on_login_change, NULL);
    form_row(f, N_("Root may log in"), P.root);

    form_heading(f, N_("Phone code"));
    P.code_state = sx_label_new(win, "", SX_LABEL_NORMAL);
    P.code_set = sx_button_new(win, _("Set up…"), SX_BUTTON_NORMAL);
    P.code_remove = sx_button_new(win, _("Remove"), SX_BUTTON_DANGER);
    sx_widget_on_change(P.code_set, on_code_set, NULL);
    sx_widget_on_change(P.code_remove, on_code_remove, NULL);
    SxWidget *cr[] = { P.code_set, P.code_remove };
    form_item(f, P.code_state, cr, 2);
    P.clock_note = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.clock_note);

    form_heading(f, N_("A new device"));
    P.newdev_state = sx_para_new(win, "", SX_LABEL_DIM);
    P.newdev = sx_button_new(win, _("Allow a new device (10 min)"), SX_BUTTON_NORMAL);
    P.newdev_done = sx_button_new(win, _("Done"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.newdev, on_newdev, NULL);
    sx_widget_on_change(P.newdev_done, on_newdev_done, NULL);
    SxWidget *dr[] = { P.newdev, P.newdev_done };
    form_item(f, P.newdev_state, dr, 2);
    P.token = form_token(f);
}

const SysPage page_ssh = {
    .area = N_("Security"), .name = N_("SSH"), .id = "security/ssh",
    .words = "ssh keys authorized_keys sshd login public key server password phone code totp two-factor 2fa remote keygen new key passphrase ed25519 rsa security key yubikey",
    .about = "Your SSH keys and who may log in here.",

    .build = build, .load = load, .apply = apply,
    .wide = 1,                          /* the whole width, two columns */
};
