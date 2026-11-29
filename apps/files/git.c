/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Git, as millerX 0.9.0 has it (random_guy's wish), without GLib: two switches in slynxsys →
 * Programs → millerSX → Git, both off by default.
 *
 * Git actions: inside a repository the right-click menu gets Git ▸ Status, Log, Diff (in your
 * terminal), Add, Commit… (what goes in, the message, "also add the other changed files") and
 * Revert… (asks first; a file that was only added is taken out of Git again, not deleted). git runs
 * with an argument list, names are names (--literal-pathspecs: "a[1].txt" never also means
 * "a1.txt"), the message goes in a file, and no fsmonitor program from a repository's config runs.
 *
 * Git colours: green new, red changed, a folder the colour of what's inside. git keeps the state
 * itself, so nothing is stored here: "git status" is asked about the shown folder only, in a child
 * process (a big repository can't stop the window), each time the folder is read. git status runs
 * by itself, not on a click, so a repository's own config must not be able to run programs through
 * it: git is asked which repository it really uses, bare repositories found by searching are
 * refused, a config with filters, includes or fsmonitor (or a zero byte) gets no colours, hooks and
 * fsmonitor are off, submodules aren't looked into. Never as root. (millerX's 0.8.8 review.) */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* the colours' git: nothing from the repository runs. protocol.allow=never (and GIT_NO_LAZY_FETCH=1,
 * set in git_run): a "partial clone" config can make status fetch missing objects through a command
 * of its own (remote.*.uploadpack, an ssh command); that was a way past the risky-config check
 * (security review: shown with git 2.56) */
static const char *const GIT_SAFE[] = { "git", "--no-optional-locks", "--literal-pathspecs", "-c",
                                        "safe.bareRepository=explicit", "-c", "core.fsmonitor=false", "-c",
                                        "core.hooksPath=/dev/null", "-c", "protocol.allow=never", NULL };
/* the menu's own git: what you'd type yourself (your hooks run on Commit), but names literal and no
 * fsmonitor program from the repository's config */
static const char *const GIT_MENU[] = { "git", "--literal-pathspecs", "-c", "core.fsmonitor=false", NULL };

int git_actions_on(void)
{
    return sx_setting_bool("miller", "git", 0);
}

int git_colours_on(void)
{
    return sx_setting_bool("miller", "git", 0) && sx_setting_bool("miller", "git-colours", 0) && geteuid() != 0;
}

/* ---- running git: an argument list, its output (bytes, NULs too) --------------------------------- */
typedef struct {
    char *data;
    size_t len;
} Out;

/* base… then -C dir then args…; 0 when it exited 0. out/err may be NULL (then thrown away). */
/* millerSX ignores SIGCHLD (what it starts never lingers as a zombie), so it can't wait for git
 * itself: a helper child takes SIGCHLD back for itself, starts git, waits for it and says its exit
 * status in a pipe of its own */
static int git_run(const char *const *base, const char *dir, char *const *args, int n, Out *out, Out *err)
{
    int po[2], pe[2], ps[2];
    if (pipe2(po, O_CLOEXEC) || pipe2(pe, O_CLOEXEC) || pipe2(ps, O_CLOEXEC))
        return -1;
    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGCHLD, SIG_DFL);
        close(po[0]);
        close(pe[0]);
        close(ps[0]);
        pid_t g = fork();
        if (g > 0) {                    /* the helper: wait for git, say how it went */
            close(po[1]);
            close(pe[1]);
            int st = 0;
            while (waitpid(g, &st, 0) < 0 && errno == EINTR)
                ;
            unsigned char code = WIFEXITED(st) ? (unsigned char) WEXITSTATUS(st) : 255;
            if (write(ps[1], &code, 1) != 1)
                _exit(1);
            _exit(0);
        }
        if (g < 0)
            _exit(1);
        close(ps[1]);
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0)
            dup2(nul, 0);
        dup2(po[1], 1);
        dup2(pe[1], 2);
        if (base == GIT_SAFE)
            setenv("GIT_NO_LAZY_FETCH", "1", 1);   /* never fetch what's missing (see GIT_SAFE) */
        int k = 0;
        while (base[k])
            k++;
        char **argv = calloc((size_t) (k + 3 + n), sizeof *argv);
        int a = 0;
        for (int i = 0; i < k; i++)
            argv[a++] = (char *) base[i];
        argv[a++] = (char *) "-C";
        argv[a++] = (char *) dir;
        for (int i = 0; i < n; i++)
            argv[a++] = args[i];
        argv[a] = NULL;
        setenv("GIT_TERMINAL_PROMPT", "0", 1);         /* never a password question in our window */
        execvp("git", argv);
        _exit(127);
    }
    close(po[1]);
    close(pe[1]);
    close(ps[1]);
    if (pid < 0) {
        close(po[0]);
        close(pe[0]);
        close(ps[0]);
        return -1;
    }
    Out o = { 0 }, e = { 0 };
    int fds[2] = { po[0], pe[0] }, open_n = 2;
    Out *to[2] = { &o, &e };
    while (open_n) {                                    /* both read as they come: neither pipe fills up */
        fd_set rs;
        FD_ZERO(&rs);
        for (int i = 0; i < 2; i++)
            if (fds[i] >= 0)
                FD_SET(fds[i], &rs);
        if (select((po[0] > pe[0] ? po[0] : pe[0]) + 1, &rs, NULL, NULL, NULL) < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        for (int i = 0; i < 2; i++) {
            if (fds[i] < 0 || !FD_ISSET(fds[i], &rs))
                continue;
            char buf[8192];
            ssize_t r = read(fds[i], buf, sizeof buf);
            if (r <= 0) {
                close(fds[i]);
                fds[i] = -1;
                open_n--;
                continue;
            }
            char *g = realloc(to[i]->data, to[i]->len + (size_t) r + 1);
            if (!g)
                continue;
            to[i]->data = g;
            memcpy(g + to[i]->len, buf, (size_t) r);
            to[i]->len += (size_t) r;
            g[to[i]->len] = 0;
        }
    }
    for (int i = 0; i < 2; i++)
        if (fds[i] >= 0)
            close(fds[i]);
    unsigned char code = 255;           /* no word from the helper: it didn't work */
    while (read(ps[0], &code, 1) < 0 && errno == EINTR)
        ;
    close(ps[0]);
    waitpid(pid, NULL, WNOHANG);
    if (out)
        *out = o;
    else
        free(o.data);
    if (err)
        *err = e;
    else
        free(e.data);
    return code == 0 ? 0 : 1;
}

/* the text, its ends stripped (a message for people) */
static const char *said(Out *o, const char *otherwise)
{
    if (!o->data)
        return otherwise;
    char *s = o->data;
    while (*s && isspace((unsigned char) *s))
        s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char) s[n - 1]))
        s[--n] = 0;
    /* one line for the status line: its breaks and tabs become single spaces */
    char *w = s;
    for (char *r = s; *r; r++) {
        int sp = *r == '\n' || *r == '\r' || *r == '\t' || *r == ' ';
        if (sp && w > s && w[-1] == ' ')
            continue;
        *w++ = sp ? ' ' : *r;
    }
    *w = 0;
    return *s ? s : otherwise;
}

/* a .git somewhere above dir (or dir itself)? Cheap, runs nothing: most folders aren't in a
 * repository, and then git isn't started at all */
static int has_dotgit(const char *dir)
{
    char d[PATH_MAX];
    snprintf(d, sizeof d, "%s", dir);
    for (;;) {
        char g[PATH_MAX + 8];
        snprintf(g, sizeof g, "%s/.git", strcmp(d, "/") ? d : "");
        if (!access(g, F_OK))
            return 1;
        char *sl = strrchr(d, '/');
        if (!sl || !strcmp(d, "/"))
            return 0;
        if (sl == d)
            d[1] = 0;
        else
            *sl = 0;
    }
}

/* the repository a folder is in (its top, written to top), 0 if none */
static int git_top(const char *dir, char *top, size_t n)
{
    char real[PATH_MAX];
    if (!realpath(dir, real) || !has_dotgit(real))
        return 0;
    char *args[] = { (char *) "rev-parse", (char *) "--show-toplevel" };
    Out o = { 0 };
    int ok = git_run(GIT_MENU, dir, args, 2, &o, NULL) == 0 && o.data;
    if (ok) {
        size_t l = strlen(o.data);
        while (l && o.data[l - 1] == '\n')          /* only the line's end: a name may end in a space */
            o.data[--l] = 0;
        ok = l > 0;
        snprintf(top, n, "%s", o.data);
    }
    free(o.data);
    return ok;
}

/* ---- the menu --------------------------------------------------------------------------------- */
enum { G_STATUS, G_LOG, G_DIFF, G_ADD, G_COMMIT, G_REVERT };

static struct {
    char top[PATH_MAX];
    char **paths;
    int n;
} G;

static void g_forget(void)
{
    for (int i = 0; i < G.n; i++)
        free(G.paths[i]);
    free(G.paths);
    G.paths = NULL;
    G.n = 0;
}

/* "git <what> -- paths…" in your terminal, waiting for Enter at the end */
static void in_terminal(const char *const *what, int nw)
{
    int k = 0;
    while (GIT_MENU[k])
        k++;
    char **argv = calloc((size_t) (4 + k - 1 + nw + 1 + G.n + 1), sizeof *argv);
    int a = 0;
    argv[a++] = (char *) "/bin/sh";
    argv[a++] = (char *) "-c";
    argv[a++] = (char *) "git --literal-pathspecs -c core.fsmonitor=false \"$@\"; echo; "
                         "printf '[finished: press Enter]'; read x";
    argv[a++] = (char *) "millersx-git";                /* $0 */
    for (int i = 0; i < nw; i++)
        argv[a++] = (char *) what[i];
    argv[a++] = (char *) "--";
    for (int i = 0; i < G.n; i++)
        argv[a++] = G.paths[i];
    argv[a] = NULL;
    sx_spawn_terminal(argv, G.top);
    free(argv);
}

/* git with what + "--" + the paths; its words in a message if it fails; 0 when it worked */
static int on_paths(const char *const *what, int nw, const char *fail)
{
    char **args = calloc((size_t) (nw + 1 + G.n), sizeof *args);
    int a = 0;
    for (int i = 0; i < nw; i++)
        args[a++] = (char *) what[i];
    args[a++] = (char *) "--";
    for (int i = 0; i < G.n; i++)
        args[a++] = G.paths[i];
    Out e = { 0 };
    int r = git_run(GIT_MENU, G.top, args, a, NULL, &e);
    free(args);
    if (r) {
        char m[1200];
        snprintf(m, sizeof m, "%s: %s", fail, said(&e, _("git didn't say why.")));
        files_message(m);
    }
    free(e.data);
    return r;
}

/* ---- Commit… ---- */
static int COMMIT_OTHERS;

static void commit_answer(int button, const char *text, int ticked, void *data)
{
    (void) data;
    if (button != 1)
        return;
    while (*text && isspace((unsigned char) *text))
        text++;
    if (!*text) {
        files_message(_("Not committed: a commit needs a message."));
        return;
    }
    Out e = { 0 };
    if (ticked && COMMIT_OTHERS) {
        char *add[] = { (char *) "add", (char *) "-A" };
        if (git_run(GIT_MENU, G.top, add, 2, NULL, &e)) {
            char m[1200];
            snprintf(m, sizeof m, "%s: %s", _("Couldn't add the changed files"), said(&e, _("git didn't say why.")));
            files_message(m);
            free(e.data);
            return;
        }
        free(e.data);
        e = (Out) { 0 };
    }
    /* the message in a file of its own (0600), never on the command line */
    char tmp[] = "/tmp/millersx-commit-XXXXXX";
    int fd = mkostemp(tmp, O_CLOEXEC);
    size_t len = strlen(text);
    int written = fd >= 0 && write(fd, text, len) == (ssize_t) len;
    if (fd >= 0)
        close(fd);
    if (!written) {
        if (fd >= 0)
            unlink(tmp);
        files_message(_("Couldn't commit: the message couldn't be written to a temporary file."));
        return;
    }
    char *args[] = { (char *) "commit", (char *) "-F", tmp };
    Out o = { 0 };
    int r = git_run(GIT_MENU, G.top, args, 3, &o, &e);
    unlink(tmp);
    char m[1400];
    if (!r) {
        char first[300];
        snprintf(first, sizeof first, "%.*s", (int) strcspn(text, "\n"), text);
        snprintf(m, sizeof m, _("Committed: %s"), first);
    } else {                                            /* git says why: no name set, a hook said no … */
        snprintf(m, sizeof m, "%s: %s", _("Couldn't commit"), said(&e, said(&o, _("git didn't say why."))));
    }
    files_message(m);
    free(o.data);
    free(e.data);
    files_reload_all();                                 /* the colours change */
}

static void do_commit(void)
{
    char *st[] = { (char *) "status", (char *) "--porcelain=v1", (char *) "-z" };
    Out o = { 0 };
    int staged = 0;
    COMMIT_OTHERS = 0;
    char list[2048] = "";
    size_t ll = 0;
    if (!git_run(GIT_MENU, G.top, st, 3, &o, NULL) && o.data) {
        for (char *p = o.data; p < o.data + o.len && *p; p += strlen(p) + 1) {
            if (strlen(p) < 4)
                continue;
            char x = p[0], y = p[1];
            const char *name = p + 3;
            if (x != ' ' && x != '?' && x != '!') {
                if (staged < 12 && ll < sizeof list - 200)
                    ll += (size_t) snprintf(list + ll, sizeof list - ll, "\n    %c  %.150s", x, name);
                staged++;
            }
            if ((y != ' ' && y != '!') || x == '?')
                COMMIT_OTHERS++;
            if (x == 'R' || x == 'C' || y == 'R' || y == 'C')   /* a rename: the old name follows */
                p += strlen(p) + 1;
        }
    }
    free(o.data);
    if (!staged && !COMMIT_OTHERS) {
        files_message(_("Nothing to commit: no changes in this repository."));
        return;
    }
    if (staged > 12)
        snprintf(list + ll, sizeof list - ll, _("\n    … and %d more"), staged - 12);
    char branch[256] = "";
    char *ba[] = { (char *) "symbolic-ref", (char *) "--short", (char *) "-q", (char *) "HEAD" };
    Out b = { 0 };
    if (!git_run(GIT_MENU, G.top, ba, 4, &b, NULL) && b.data)
        snprintf(branch, sizeof branch, "%s", said(&b, ""));
    free(b.data);
    const char *repo = strrchr(G.top, '/') ? strrchr(G.top, '/') + 1 : G.top;
    char title[600], text[3000], tick[200];
    if (*branch)
        snprintf(title, sizeof title, _("Commit to “%s” (branch %s)"), repo, branch);
    else
        snprintf(title, sizeof title, _("Commit to “%s”"), repo);
    if (staged)
        snprintf(text, sizeof text, "%s%s\n\n%s", _("These go in:"), list,
                 _("The message (its first line is the title):"));
    else
        snprintf(text, sizeof text, "%s\n\n%s", _("Nothing is added yet: tick the box to commit every changed file."),
                 _("The message (its first line is the title):"));
    snprintf(tick, sizeof tick, ngettext("Also add the other changed file (%d)", "Also add the other changed files (%d)",
                                         (unsigned long) COMMIT_OTHERS), COMMIT_OTHERS);
    static const char *const B[] = { N_("Cancel"), N_("Commit") };
    const char *b2[2] = { _(B[0]), _(B[1]) };
    SxAskOpts opts = { .value = "", .select_to = -1, .tick = COMMIT_OTHERS ? tick : NULL };
    sx_ask_full(files_window()->app, files_window(), title, text, b2, 2, &opts, commit_answer, NULL);
}

/* ---- Revert… ----
 * "git restore --source=HEAD" deletes a file that is only added (it isn't in HEAD): those are first
 * just taken out of Git again (restore --staged), so they are untracked and the restore leaves them
 * alone; then everything else gets its committed version back. */
static void do_revert(void)
{
    char **ask = calloc((size_t) (6 + G.n), sizeof *ask);
    int a = 0;
    const char *q[] = { "diff", "--cached", "--name-only", "--diff-filter=A", "-z", "--" };
    for (int i = 0; i < 6; i++)
        ask[a++] = (char *) q[i];
    for (int i = 0; i < G.n; i++)
        ask[a++] = G.paths[i];
    Out o = { 0 };
    char **added = NULL;
    int na = 0;
    if (!git_run(GIT_MENU, G.top, ask, a, &o, NULL) && o.data)
        for (char *p = o.data; p < o.data + o.len && *p; p += strlen(p) + 1) {
            added = realloc(added, sizeof *added * (size_t) (na + 1));
            added[na++] = strdup(p);                    /* relative to the top */
        }
    free(o.data);
    free(ask);
    int ok = 1;
    if (na) {
        char **un = calloc((size_t) (3 + na), sizeof *un);
        int u = 0;
        un[u++] = (char *) "restore";
        un[u++] = (char *) "--staged";
        un[u++] = (char *) "--";
        for (int i = 0; i < na; i++)
            un[u++] = added[i];
        Out e = { 0 };
        if (git_run(GIT_MENU, G.top, un, u, NULL, &e)) {
            char m[1200];
            snprintf(m, sizeof m, "%s: %s", _("Couldn't revert"), said(&e, _("git didn't say why.")));
            files_message(m);
            ok = 0;
        }
        free(e.data);
        free(un);
    }
    /* what's left to restore: the clicked paths that weren't just such an added file */
    char **rest = calloc((size_t) (G.n ? G.n : 1), sizeof *rest);
    int nr = 0;
    size_t tl = strlen(G.top);
    for (int i = 0; ok && i < G.n; i++) {
        const char *p = G.paths[i];
        int was_added = 0;
        if (!strncmp(p, G.top, tl) && p[tl] == '/')
            for (int k = 0; k < na && !was_added; k++)
                was_added = !strcmp(p + tl + 1, added[k]);
        if (!was_added)
            rest[nr++] = G.paths[i];
    }
    if (ok && nr) {
        char **keep = G.paths;
        int kn = G.n;
        G.paths = rest, G.n = nr;
        const char *r[] = { "restore", "--source=HEAD", "--staged", "--worktree" };
        ok = on_paths(r, 4, _("Couldn't revert")) == 0;
        G.paths = keep, G.n = kn;
    }
    if (ok)
        files_message(_("Reverted to the last commit."));
    free(rest);
    for (int i = 0; i < na; i++)
        free(added[i]);
    free(added);
    files_reload_all();
}

static void revert_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        do_revert();
}

static void git_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    switch ((int) (intptr_t) d) {
    case G_STATUS: {
        const char *a[] = { "status" };
        in_terminal(a, 1);
        break;
    }
    case G_LOG: {
        const char *a[] = { "log" };
        in_terminal(a, 1);
        break;
    }
    case G_DIFF: {
        const char *a[] = { "diff", "HEAD" };           /* added and not added, both */
        in_terminal(a, 2);
        break;
    }
    case G_ADD: {
        const char *a[] = { "add" };
        if (!on_paths(a, 1, _("Couldn't add to Git"))) {
            char msg[200];
            snprintf(msg, sizeof msg, ngettext("Added to Git: %d item", "Added to Git: %d items", (unsigned long) G.n), G.n);
            files_message(msg);
            files_reload_all();
        }
        break;
    }
    case G_COMMIT:
        do_commit();
        break;
    case G_REVERT: {
        const char *one = strrchr(G.paths[0], '/') ? strrchr(G.paths[0], '/') + 1 : G.paths[0];
        char t[1200];
        if (G.n == 1)
            snprintf(t, sizeof t, _("Your changes to “%s” are thrown away: Git puts back the last committed "
                                    "version. This can't be undone."), one);
        else
            snprintf(t, sizeof t, ngettext("Your changes to %d item are thrown away: Git puts back the last committed "
                                           "version. This can't be undone.",
                                           "Your changes to %d items are thrown away: Git puts back the last committed "
                                           "version. This can't be undone.", (unsigned long) G.n), G.n);
        char t2[1600];
        snprintf(t2, sizeof t2, "%s\n\n%s", t, _("A file that was only added, never committed, stays as it is: it is "
                                                 "just taken out of Git again."));
        static const char *const B[] = { N_("Cancel"), N_("Revert") };
        ops_ask_danger(_("Revert to the last commit?"), t2, B, 2, revert_answer, NULL);
        break;
    }
    }
}

/* Git ▸ on the menu, when the folder is in a repository (and the switch is on) */
void git_menu_add(SxMenu *m, char **paths, int n, const char *folder)
{
    if (!git_actions_on() || !folder || !*folder)
        return;
    char top[PATH_MAX];
    if (!git_top(folder, top, sizeof top))
        return;
    g_forget();
    snprintf(G.top, sizeof G.top, "%s", top);
    G.paths = calloc((size_t) (n > 0 ? n : 1), sizeof *G.paths);
    for (int i = 0; i < n; i++)
        G.paths[G.n++] = strdup(paths[i]);
    if (!G.n)
        G.paths[G.n++] = strdup(folder);
    SxMenu *sub = sx_menu_new(files_window()->app);
    sx_menu_add(sub, _("Status"), git_do, (void *) (intptr_t) G_STATUS);
    sx_menu_add(sub, _("Log"), git_do, (void *) (intptr_t) G_LOG);
    sx_menu_add(sub, _("Diff"), git_do, (void *) (intptr_t) G_DIFF);
    sx_menu_add_separator(sub);
    sx_menu_add(sub, _("Add"), git_do, (void *) (intptr_t) G_ADD);
    sx_menu_add(sub, _("Commit…"), git_do, (void *) (intptr_t) G_COMMIT);
    sx_menu_add_separator(sub);
    sx_menu_add(sub, _("Revert…"), git_do, (void *) (intptr_t) G_REVERT);
    sx_menu_add_sub(m, _("Git"), sub);
}

/* ---- colours --------------------------------------------------------------------------------------
 * A child process asks git about one folder and writes the answer in the pipe, one record each:
 * "N\0name\0" new, "C\0name\0" changed, "A\0\0" everything here is new (inside an untracked folder).
 * main.c reads it when the child is done (sx_watch) and colours that column's rows. */

/* one config file asks git to run something during status, or pulls in a file that could. Read
 * whole: a zero byte would end a text search early while git reads on, so it counts as risky. */
static int risky_config(const char *file)
{
    FILE *f = fopen(file, "r");
    if (!f)
        return 0;
    char *text = NULL;
    size_t cap = 0, len = 0;
    char buf[8192];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0 && len < (1 << 22)) {
        char *g = realloc(text, len + r + 1);
        if (!g)
            break;
        text = g, cap = len + r + 1;
        memcpy(text + len, buf, r);
        len += r;
    }
    fclose(f);
    (void) cap;
    if (!text)
        return 0;
    int risky = memchr(text, 0, len) != NULL;
    text[len] = 0;
    for (size_t i = 0; !risky && i < len; i++)
        text[i] = (char) tolower((unsigned char) text[i]);
    if (!risky)
        risky = strstr(text, "[filter") || strstr(text, "[include") || strstr(text, "fsmonitor");
    free(text);
    return risky;
}

/* the git dir git itself uses: its config, a worktree's own, and the main repository's */
static int gitdir_risky(const char *gitdir)
{
    const char *names[] = { "config", "config.worktree" };
    for (int i = 0; i < 2; i++) {
        char f[PATH_MAX + 32];
        snprintf(f, sizeof f, "%s/%s", gitdir, names[i]);
        if (risky_config(f))
            return 1;
    }
    char cd[PATH_MAX + 16];
    snprintf(cd, sizeof cd, "%s/commondir", gitdir);
    FILE *f = fopen(cd, "r");
    if (!f)
        return 0;
    char common[PATH_MAX] = "";
    if (!fgets(common, sizeof common, f))
        common[0] = 0;
    fclose(f);
    common[strcspn(common, "\r\n")] = 0;
    if (!*common)
        return 0;
    char cfg[PATH_MAX * 2 + 16];
    if (common[0] == '/')
        snprintf(cfg, sizeof cfg, "%s/config", common);
    else
        snprintf(cfg, sizeof cfg, "%s/%s/config", gitdir, common);
    return risky_config(cfg);
}

static void say(int fd, char kind, const char *name, size_t n)
{
    char k[2] = { kind, 0 };
    if (write(fd, k, 2) != 2 || write(fd, name, n) != (ssize_t) n || write(fd, "", 1) != 1)
        _exit(1);
}

/* in the child: which repository, is it safe, what's its status here */
static void status_child(const char *dir, int fd)
{
    char real[PATH_MAX];
    if (!realpath(dir, real) || !has_dotgit(real))
        _exit(0);
    char *where[] = { (char *) "rev-parse", (char *) "--absolute-git-dir", (char *) "--show-toplevel" };
    Out o = { 0 };
    if (git_run(GIT_SAFE, real, where, 3, &o, NULL) || !o.data)
        _exit(0);
    char *nl = strchr(o.data, '\n');
    if (!nl)
        _exit(0);                                       /* a bare repository has no top: no colours */
    *nl = 0;
    char *gitdir = o.data, *top = nl + 1;
    size_t tl = strlen(top);
    while (tl && top[tl - 1] == '\n')
        top[--tl] = 0;
    if (!tl || strchr(top, '\n') || gitdir_risky(gitdir))
        _exit(0);
    /* the folder inside the repository: "" or "src/ui/" (both real paths, so no symlink mix-up) */
    char prefix[PATH_MAX];
    if (!strcmp(real, top))
        prefix[0] = 0;
    else if (!strncmp(real, top, tl) && real[tl] == '/')
        snprintf(prefix, sizeof prefix, "%s/", real + tl + 1);
    else
        _exit(0);
    char *st[] = { (char *) "status", (char *) "--porcelain=v1", (char *) "-z", (char *) "--untracked-files=normal",
                   (char *) "--ignore-submodules=all", (char *) "--", (char *) "." };
    Out s = { 0 };
    if (git_run(GIT_SAFE, real, st, 7, &s, NULL) || !s.data)
        _exit(0);
    /* porcelain v1, -z: "XY path\0", a rename or copy (in X or Y) adds "old\0"; paths from the top */
    size_t pl = strlen(prefix);
    const char *p = s.data, *end = s.data + s.len;
    while (p < end) {
        const char *z = memchr(p, 0, (size_t) (end - p));
        if (!z || z - p < 4)
            break;
        char x = p[0], y = p[1];
        const char *path = p + 3;
        size_t n = (size_t) (z - path);
        p = z + 1;
        if (x == 'R' || x == 'C' || y == 'R' || y == 'C') {     /* skip the old name */
            const char *z2 = memchr(p, 0, (size_t) (end - p));
            p = z2 ? z2 + 1 : end;
        }
        if (x == '!')
            continue;
        /* "?? src/new/" and we are in src/new/sub/: everything here is new */
        if (x == '?' && n && path[n - 1] == '/' && n <= pl && !strncmp(path, prefix, n)) {
            say(fd, 'A', "", 0);
            continue;
        }
        if (n <= pl || strncmp(path, prefix, pl))
            continue;
        const char *rest = path + pl;
        const char *slash = memchr(rest, '/', (size_t) (z - rest));
        size_t nn = slash ? (size_t) (slash - rest) : (size_t) (z - rest);
        if (nn)
            say(fd, (x == '?' || (x == 'A' && y != 'M' && y != 'D')) ? 'N' : 'C', rest, nn);
    }
    _exit(0);
}

/* starts the child for dir; its pipe's reading end, or -1 (then no colours) */
int git_status_start(const char *dir, pid_t *pid)
{
    if (!git_colours_on() || !dir || !*dir)
        return -1;
    int p[2];
    if (pipe2(p, O_CLOEXEC))
        return -1;
    *pid = fork();
    if (*pid == 0) {
        close(p[0]);
        signal(SIGPIPE, SIG_DFL);
        status_child(dir, p[1]);
        _exit(0);
    }
    close(p[1]);
    if (*pid < 0) {
        close(p[0]);
        return -1;
    }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    return p[0];
}
