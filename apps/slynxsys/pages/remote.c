/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Server → Remote machines: the hosts in ~/.ssh/config (Host, HostName, User, Port, IdentityFile),
 * whether each one answers a ping (and how fast), and per row a terminal: ssh <host> in slynxterm,
 * a line first saying where it goes (user@address:port, the key), and the window stays when ssh
 * ends (slynxterm --hold), so an error can be read.
 *
 * A ping, not a knock on the SSH port: servers with fail2ban in its stricter modes count connections
 * that open and close without logging in, and can ban the address they came from. A server that
 * doesn't answer pings (some don't, on purpose) shows as such; SSH may still work.
 *
 * No hosts yet: "such empty", what the page is for, and Create new: a small window whose machine
 * goes into ~/.ssh/config (Host, HostName, User, Port, IdentityFile). */
#define _GNU_SOURCE
#include "../sys.h"
#include "../remote.h"
#include <fcntl.h>
#include <limits.h>
#include <strings.h>
#include <glob.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXH 64
enum { G_PICKED = 1, G_NONE, G_LIST };
enum { ST_UNKNOWN, ST_CHECKING, ST_UP, ST_DOWN };

typedef struct {
    char host[96], name[256], user[64], key[300];
    int port, state, ms, fd;
    pid_t pid;                      /* its ping, while it runs */
    char out[512];
    size_t len;
} Host;

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Host h[MAXH];
    int n, picked, timer;
    char text[MAXH][300];
    const char *rows[MAXH];
    SxWidget *head, *check, *list, *name, *info, *term, *create, *create2;
} P;

/* what ssh will really use for a machine: ssh -G reads the settings (Host *, wildcard blocks,
 * Match, Include: the first value wins, as for ssh) and connects to nothing. A key of its own comes
 * back as a full path; ssh's own defaults (~/.ssh/id_*) as they are: those are "ssh's default key" */
static void ssh_effective(Host *h)
{
    char *argv[] = { "ssh", "-G", "--", h->host, NULL };
    char *out = NULL;
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) != 0 || !out) {
        free(out);
        return;                         /* no ssh, or it didn't like the settings: what the file says */
    }
    const char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    for (char *save = NULL, *l = strtok_r(out, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char k[32], v[600];
        if (sscanf(l, "%31s %599[^\n]", k, v) != 2)
            continue;
        if (!strcmp(k, "user"))
            snprintf(h->user, sizeof h->user, "%.63s", v);
        else if (!strcmp(k, "hostname"))
            snprintf(h->name, sizeof h->name, "%.255s", v);
        else if (!strcmp(k, "port"))
            h->port = atoi(v) > 0 ? atoi(v) : 22;
        else if (!strcmp(k, "identityfile") && !*h->key && strncmp(v, "~/.ssh/id_", 10)) {
            if (hl && !strncmp(v, home, hl) && v[hl] == '/')    /* shown short: ~/.ssh/… */
                snprintf(h->key, sizeof h->key, "~%.297s", v + hl);
            else
                snprintf(h->key, sizeof h->key, "%.299s", v);
        }
    }
    free(out);
}

/* the machines: every Host in ~/.ssh/config and its Includes (remote.c, as the other pages read
 * them), each with what ssh will use for it */
static void read_config(void)
{
    SshHost sh[MAXH];
    int n = remote_ssh_hosts(sh, MAXH);
    P.n = 0;
    for (int i = 0; i < n && P.n < MAXH; i++) {
        if (sh[i].name[0] == '-')
            continue;                   /* never a name ssh could take for an option */
        Host *cur = &P.h[P.n++];
        memset(cur, 0, sizeof *cur);
        snprintf(cur->host, sizeof cur->host, "%.95s", sh[i].name);
        snprintf(cur->name, sizeof cur->name, "%.255s", *sh[i].address ? sh[i].address : sh[i].name);
        snprintf(cur->user, sizeof cur->user, "%.63s", sh[i].user);
        cur->port = 22;
        cur->fd = -1;
        ssh_effective(cur);
    }
}

static const char *state_word(const Host *h, char *buf, size_t n)
{
    switch (h->state) {
    case ST_CHECKING:
        return _("checking …");
    case ST_UP:
        if (h->ms < 1)
            snprintf(buf, n, "%s", _("answers (under 1 ms)"));
        else
            snprintf(buf, n, _("answers (%d ms)"), h->ms);
        return buf;
    case ST_DOWN:
        return _("doesn't answer pings");
    }
    return "";
}

static void fill(void)
{
    int up = 0, down = 0;
    for (int i = 0; i < P.n; i++) {
        char b[48];
        up += P.h[i].state == ST_UP;
        down += P.h[i].state == ST_DOWN;
        Host *h = &P.h[i];
        snprintf(P.text[i], sizeof P.text[0], "%.40s\t%.40s%s%.80s:%d\t%.30s\t%.80s", h->host, h->user, *h->user ? "@" : "",
                 h->name, h->port, state_word(h, b, sizeof b), *h->key ? h->key : _("ssh's default key"));   /* shown */
        P.rows[i] = P.text[i];
    }
    sx_list_set_items(P.list, P.rows, P.n, P.picked < P.n ? P.picked : -1);
    static const char *const ICON[] = { "slynxterm" }, *const TIP[] = { N_("Terminal (ssh)") };
    for (int i = 0; i < P.n; i++)
        sx_list_row_actions(P.list, i, ICON, TIP, 1);
    form_show_group(P.form, G_NONE, P.n == 0);
    form_show_group(P.form, G_LIST, P.n > 0);
    char t[160], m[64];
    snprintf(m, sizeof m, ngettext("%d machine", "%d machines", (unsigned long) P.n), P.n);
    /* TRANSLATORS: %s is "3 machines"; then how many answer pings and how many don't */
    snprintf(t, sizeof t, ngettext("%s   ·   %d answers pings, %d don't", "%s   ·   %d answer pings, %d don't",
                                   (unsigned long) up), m, up, down);
    sx_label_set(P.head, t);
    sx_window_relayout(form_window(P.form));
}

/* ---- does it answer: one ping each, all at once ---- */
static void poll_checks(SxApp *a, void *d)
{
    (void) d;
    P.timer = 0;
    int busy = 0;
    for (int i = 0; i < P.n; i++) {
        Host *h = &P.h[i];
        if (!h->pid)
            continue;
        ssize_t k;
        while (h->fd >= 0 && (k = read(h->fd, h->out + h->len, sizeof h->out - 1 - h->len)) > 0)
            h->len += (size_t) k;
        int st;
        if (waitpid(h->pid, &st, WNOHANG) == 0) {
            busy = 1;
            continue;
        }
        h->pid = 0;
        if (h->fd >= 0)
            close(h->fd);
        h->fd = -1;
        h->out[h->len] = 0;
        const char *t = strstr(h->out, "time=");
        h->state = WIFEXITED(st) && WEXITSTATUS(st) == 0 ? ST_UP : ST_DOWN;
        h->ms = t ? (int) (atof(t + 5) + 0.5) : 0;
    }
    if (!sys_form_is(P.form, P.token))
        return;                         /* another page by now: the pings are reaped all the same */
    fill();
    if (busy)
        P.timer = sx_after(a, 150, poll_checks, NULL);
}

static void check_all(void)
{
    for (int i = 0; i < P.n; i++) {
        Host *h = &P.h[i];
        if (h->pid)
            continue;                   /* still at it */
        int pp[2];
        if (pipe(pp))
            continue;
        pid_t p = fork();
        if (p == 0) {
            dup2(pp[1], 1);
            int nul = open("/dev/null", O_WRONLY);
            if (nul >= 0)
                dup2(nul, 2);
            close(pp[0]);
            execlp("ping", "ping", "-c", "1", "-W", "3", "-n", "--", h->name, (char *) NULL);
            _exit(127);
        }
        close(pp[1]);
        if (p < 0) {
            close(pp[0]);
            continue;
        }
        fcntl(pp[0], F_SETFL, O_NONBLOCK);
        fcntl(pp[0], F_SETFD, FD_CLOEXEC);
        h->pid = p, h->fd = pp[0], h->len = 0, h->state = ST_CHECKING;
    }
    fill();
    if (!P.timer)
        P.timer = sx_after(sys_app(), 150, poll_checks, NULL);
}

/* ---- Create new: a machine into ~/.ssh/config ---- */
typedef struct {
    SysDialog *d;
    SxWidget *host, *addr, *user, *port, *key;
    char keys[16][300];
    const char *key_names[17];
    int n_keys;
} New;

static void new_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
}

static int plain(const char *s, const char *extra)
{
    if (!*s)
        return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr(extra, *s)))
            return 0;
    return 1;
}

static void new_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

/* a Host block into ~/.ssh/config (out: away again): before a "Host *" block if there is one (ssh takes the first
 * value it finds, so after the defaults the new machine's User or Port would lose to them), else at the end. Written
 * as a new file and renamed over (a config kept as a link: its target). 0: not written, the file is as it was */
int ssh_config_block(const char *block, int out)
{
    char dir[600], path[620], real[PATH_MAX], tmp[PATH_MAX + 8];
    snprintf(dir, sizeof dir, "%s/.ssh", getenv("HOME") ? getenv("HOME") : "");
    mkdir(dir, 0700);
    snprintf(path, sizeof path, "%s/config", dir);
    if (!realpath(path, real))
        snprintf(real, sizeof real, "%s", path);
    char *old = NULL;
    size_t on = 0;
    int bad = 0;
    FILE *in = fopen(real, "r");
    if (in) {
        char buf[4096];
        size_t r;
        while ((r = fread(buf, 1, sizeof buf, in)) > 0) {
            char *o = realloc(old, on + r + 1);
            if (!o) {
                bad = 1;
                break;
            }
            old = o;
            memcpy(old + on, buf, r);
            on += r;
        }
        bad |= ferror(in) != 0;
        fclose(in);
        if (old)
            old[on] = 0;
    } else {
        bad = errno != ENOENT;
    }
    if (bad) {                          /* not all of it read: never written over */
        free(old);
        return 0;
    }
    char *cut = out && old ? strstr(old, block) : NULL;
    if (out && !cut) {
        free(old);
        return 1;                       /* not in there */
    }
    if (cut) {                          /* out again, with the blank line that came with it */
        size_t bl = strlen(block);
        if (cut >= old + 2 && cut[-1] == '\n' && cut[-2] == '\n' && (!cut[bl] || cut[bl] == '\n'))
            cut--, bl++;
        memmove(cut, cut + bl, on - (size_t) (cut - old) - bl + 1);
        on -= bl;
    }
    size_t at = on;                     /* where the block goes: the start of the first "Host *" line */
    for (size_t i = 0; !out && old && i < on; i = strchr(old + i, '\n') ? (size_t) (strchr(old + i, '\n') - old) + 1 : on) {
        const char *l = old + i;
        while (*l == ' ' || *l == '\t')
            l++;
        if (strncasecmp(l, "host", 4) || (l[4] != ' ' && l[4] != '\t' && l[4] != '='))
            continue;
        l += 4;
        while (*l == ' ' || *l == '\t' || *l == '=')
            l++;
        if (*l == '*' && (l[1] == '\n' || l[1] == 0 || l[1] == ' ' || l[1] == '\t' || l[1] == '\r')) {
            at = i;
            break;
        }
    }
    snprintf(tmp, sizeof tmp, "%s.new", real);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        free(old);
        return 0;
    }
    if (at > 0)
        fwrite(old, 1, at, f);
    if (!out && at > 0 && old[at - 1] != '\n')
        fputc('\n', f);
    if (!out && at > 0 && !(at >= 2 && old[at - 1] == '\n' && old[at - 2] == '\n'))
        fputc('\n', f);                /* a blank line before it */
    if (!out)
        fputs(block, f);
    if (at < on)
        fprintf(f, "\n%s", old + at);  /* the defaults after it, as they were */
    free(old);
    struct stat st;
    if (stat(real, &st) == 0)
        fchmod(fileno(f), st.st_mode & 07777);
    int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    fclose(f);
    if (!ok || rename(tmp, real) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static void new_add(SxWidget *w, void *data)
{
    (void) w;
    New *n = sys_dialog_data(data);
    const char *host = sx_entry_get(n->host), *addr = sx_entry_get(n->addr), *user = sx_entry_get(n->user),
               *port = sx_entry_get(n->port);
    if (!plain(host, "._-")) {
        sys_dialog_status(n->d, _("A name: letters, digits, . _ - (like vps or homeserver)."));
        return;
    }
    if (!plain(addr, ".-:_")) {
        sys_dialog_status(n->d, _("The address: a host name or an IP address."));
        return;
    }
    if (*user && !plain(user, "._-")) {
        sys_dialog_status(n->d, _("The user: letters, digits, . _ -"));
        return;
    }
    int pn = *port ? atoi(port) : 22;
    if (pn < 1 || pn > 65535 || (*port && !plain(port, ""))) {
        sys_dialog_status(n->d, _("The port: a number (22 if you leave it empty)."));
        return;
    }
    for (int i = 0; i < P.n; i++)
        if (!strcasecmp(P.h[i].host, host)) {
            sys_dialog_status(n->d, _("There's a machine with that name already."));
            return;
        }
    int k = sx_dropdown_get(n->key);
    char block[1400];
    int bl = snprintf(block, sizeof block, "Host %s\n    HostName %s\n", host, addr);
    if (*user)
        bl += snprintf(block + bl, sizeof block - (size_t) bl, "    User %s\n", user);
    if (pn != 22)
        bl += snprintf(block + bl, sizeof block - (size_t) bl, "    Port %d\n", pn);
    if (k > 0 && k <= n->n_keys)
        bl += snprintf(block + bl, sizeof block - (size_t) bl, "    IdentityFile %s\n", n->keys[k - 1]);
    if (!ssh_config_block(block, 0)) {
        sys_dialog_status(n->d, _("Couldn't write ~/.ssh/config."));
        return;
    }
    sys_dialog_close(data);
    if (sys_form_is(P.form, P.token)) {
        read_config();
        fill();
        check_all();
    }
    sys_status(_("Added to ~/.ssh/config."));
}

static void open_new(void)
{
    New *n = calloc(1, sizeof *n);
    n->d = sys_dialog_new(_("New machine"), "", 450, 300, new_gone, n);
    if (!n->d) {
        free(n);
        return;
    }
    SysForm *f = sys_dialog_form(n->d);
    SxWindow *win = form_window(f);
    n->host = sx_entry_new(win, "", _("a short name, used as: ssh <name>"));
    n->addr = sx_entry_new(win, "", _("its host name or IP address"));
    n->user = sx_entry_new(win, "", _("your user there (empty: the same as here)"));
    n->port = sx_entry_new(win, "", _("22"));
    SxWidget *fields[] = { n->host, n->addr, n->user };
    for (int i = 0; i < 3; i++)
        sx_entry_chars(fields[i], 40);
    /* your keys: the private halves next to every .pub in ~/.ssh */
    n->key_names[0] = N_("ssh's default");
    char pat[600];
    snprintf(pat, sizeof pat, "%s/.ssh/*.pub", getenv("HOME") ? getenv("HOME") : "");
    glob_t g;
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc && n->n_keys < 16; i++) {
            char priv[300];
            snprintf(priv, sizeof priv, "%.*s", (int) (strlen(g.gl_pathv[i]) - 4), g.gl_pathv[i]);
            if (access(priv, F_OK) != 0)
                continue;
            const char *h = getenv("HOME");
            size_t hl = h ? strlen(h) : 0;
            if (!sx_fits(n->keys[n->n_keys], "%s%s", h && !strncmp(priv, h, hl) ? "~" : "",
                         h && !strncmp(priv, h, hl) ? priv + hl : priv))
                continue;                       /* a cut key path is another file */
            n->key_names[n->n_keys + 1] = n->keys[n->n_keys];
            n->n_keys++;
        }
        globfree(&g);
    }
    n->key = sx_dropdown_new(win, n->key_names, n->n_keys + 1, 0);
    form_row(f, N_("Name"), n->host);
    form_row(f, N_("Address"), n->addr);
    form_row(f, N_("User"), n->user);
    form_row(f, N_("Port"), n->port);
    form_row(f, N_("Key"), n->key);
    sys_dialog_button(n->d, _("Close"), SX_BUTTON_NORMAL, new_close);
    sys_dialog_button(n->d, _("Add"), SX_BUTTON_ACCENT, new_add);
    sys_dialog_ready(n->d);
    sys_dialog_asks(n->d, NULL);
}

static void on_button(SxWidget *w, void *d)
{
    (void) d;
    if (w == P.create || w == P.create2) {
        open_new();
        return;
    }
    if (w == P.check) {
        check_all();
        return;
    }
}

/* a row's terminal: where it goes first, then ssh; the window stays when ssh ends */
static void on_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) act; (void) d;
    if (row < 0 || row >= P.n)
        return;
    P.picked = row;
    Host *h = &P.h[row];
    char line[600];
    /* TRANSLATORS: the first line in the terminal: "ssh vps → user@example.org:22 · key ~/.ssh/id_ed25519" */
    snprintf(line, sizeof line, _("ssh %s → %s%s%s:%d · key %s"), h->host, h->user, *h->user ? "@" : "", h->name, h->port,
             *h->key ? h->key : _("ssh's default"));
    char *argv[] = { "slynxterm", "--hold", "-e", "sh", "-c", "printf '%s\\n\\n' \"$1\"; exec ssh \"$2\"", "sh", line,
                     h->host, NULL };
    sys_spawn(argv);
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    P.picked = sx_list_get(w);
    fill();
}

static void load(SysForm *f)
{
    (void) f;
    read_config();
    fill();
    check_all();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    for (int i = 0; i < P.n; i++) {     /* pings from the last visit: finished off */
        if (P.h[i].pid) {
            kill(P.h[i].pid, SIGTERM);
            waitpid(P.h[i].pid, NULL, 0);
        }
        if (P.h[i].fd >= 0)
            close(P.h[i].fd);
    }
    if (P.timer)
        sx_after_cancel(sys_app(), P.timer);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    form_full_width(f);
    form_group(f, G_NONE);
    form_heading(f, N_("such empty"));
    form_text(f, N_("Hosts from ~/.ssh/config"));
    P.create = sx_button_new(win, _("Create new"), SX_BUTTON_ACCENT);
    sx_widget_on_change(P.create, on_button, NULL);
    form_row(f, NULL, P.create);
    form_group(f, G_LIST);
    P.head = sx_label_new(win, "", SX_LABEL_HEADING);
    P.check = sx_button_new(win, _("Check again"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.check, on_button, NULL);
    P.create2 = sx_button_new(win, _("Create new"), SX_BUTTON_NORMAL);     /* always there, not only when empty */
    sx_widget_on_change(P.create2, on_button, NULL);
    SxWidget *top[] = { P.create2, P.check };
    form_item(f, P.head, top, 2);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 150, 15);
    form_group(f, 0);
}

const SysPage page_remote = {
    .area = N_("Server"), .name = N_("Remote machines"), .id = "server/remote",
    .words = "remote ssh hosts machines servers terminal reachable",
    .about = "The other machines you work with.",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width */
};
