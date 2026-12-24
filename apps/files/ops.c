/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: doing things with files.
 *
 *   Ctrl+C, Ctrl+X   the picked item onto the clipboard, as file managers pass files (Thunar,
 *                    GTK's dialogs and millerX paste it, and millerSX pastes theirs)
 *   Ctrl+V           here: into the picked folder, else into the column's folder. What already
 *                    exists there is asked about once: Skip, Keep both ("name (2).ext"), Replace
 *                    (a folder: merged, what's in both replaced). Copying and moving run in the
 *                    background (cp -a, mv), the window goes on; a cut moves.
 *   Ctrl+Shift+V     the same place, but links to them (ln -s, as a drag's "Link here"); nothing
 *                    moves, a cut stays on the clipboard
 *   Delete           into the trash (the freedesktop one: ~/.local/share/Trash, or the disk's own
 *                    .Trash-UID, so Thunar's and millerX's trash show it, and put it back)
 *   Shift+Delete     gone for good, after asking
 *   F2               rename      Ctrl+Shift+N   a new folder      (menu) New file…   an empty file
 *
 * Nothing is overwritten without asking; a name with a / in it is refused. */
#define _GNU_SOURCE
#include "ops.h"
#include "files.h"
#include <errno.h>
#include <pwd.h>
#include <stdarg.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

static SxApp *A;

/* ---- a small question window: libslynx's sx_ask_full ----
 * Buttons from left to right, the last (rightmost) is the one that does it; Esc or × is -1 (here
 * that differs from the first button: Put back's "Skip"). With a field: its text selected up to
 * select_to bytes (-1: all of it), so typing replaces it. danger: something goes for good, the
 * rightmost is red and the keyboard starts on the first (Cancel), so Enter alone never deletes. */
typedef void (*AskCb)(int button, const char *text, void *data);

static int ASK_CHECKED;              /* the question's tick box, as it was when answered */

typedef struct {
    AskCb cb;
    void *data;
} Carry;

static void carried(int button, const char *text, int ticked, void *d)
{
    Carry c = *(Carry *) d;
    free(d);
    ASK_CHECKED = ticked;
    c.cb(button, text, c.data);
}

static void ask_opts(const char *title, const char *text, const char *const *buttons, int n, AskCb cb, void *data,
                     SxAskOpts o)
{
    Carry *c = malloc(sizeof *c);
    if (!c)
        return;
    c->cb = cb, c->data = data;
    o.esc_minus = 1;
    const char *own[8];                 /* the buttons in your language: the tables hold N_() texts */
    if (n > 0 && n <= 8) {
        for (int i = 0; i < n; i++)
            own[i] = _(buttons[i]);
        buttons = own;
    }
    sx_ask_full(A, files_window(), title, text, buttons, n, &o, carried, c);
}

static void ask_full(const char *title, const char *text, const char *entry, int select_to,
                     const char *const *buttons, int n, AskCb cb, void *data, int danger)
{
    ask_opts(title, text, buttons, n, cb, data, (SxAskOpts) { .value = entry, .select_to = select_to, .danger = danger });
}

/* the same with a tick box under the text ("Do this for the rest too"); ASK_CHECKED in cb says it */
static void ask_ticked(const char *title, const char *text, const char *tick, const char *const *buttons, int n,
                       AskCb cb, void *data)
{
    ask_opts(title, text, buttons, n, cb, data, (SxAskOpts) { .tick = tick });
}

static void ask(const char *title, const char *text, const char *entry, int select_to, const char *const *buttons,
                int n, AskCb cb, void *data)
{
    ask_full(title, text, entry, select_to, buttons, n, cb, data, 0);
}

static void message(const char *fmt, const char *a1, const char *a2)
{
    char m[PATH_MAX * 2 + 200];
    snprintf(m, sizeof m, fmt, a1 ? a1 : "", a2 ? a2 : "");
    files_message(m);
}

/* dir + name; 0 when it doesn't fit: a cut path is another place, never copied or moved to */
static int join(char *out, size_t n, const char *dir, const char *name)
{
    return sx_fitsn(out, n, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", name);
}

/* "name (2).ext": the first free one; "" when none fits */
/* a name is taken when anything has it, a link too, even one whose target is gone: access() follows
 * links, so a dead link looked free and ln -s failed ("no permission, or the disk is full?", brobr),
 * or a paste or Put back went over it without asking */
int ops_taken(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

/* "name.ext", 2 → "name (2).ext" */
static void number_name(char *out, size_t n, const char *name, int k)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name)
        dot = name + strlen(name);
    snprintf(out, n, "%.*s (%d)%s", (int) (dot - name), name, k, dot);
}

static void free_name(char *out, size_t n, const char *dir, const char *name)
{
    for (int k = 2; k < 10000; k++) {
        char cand[NAME_MAX + 32];
        number_name(cand, sizeof cand, name, k);
        if (!join(out, n, dir, cand))
            break;
        if (!ops_taken(out))
            return;
    }
    *out = 0;
}

/* ---- jobs in the background: copy, move, delete ---- */
/* ---- jobs in the background, with how far they got and a Cancel (millerX's bar) ----
 * The child of ours runs the steps and says in the pipe, one line each:
 *   t:BYTES    how much there is to copy          p:BYTES   how much is there so far
 *   s:I/N      steps done                          f:PATH    this one didn't work
 *   n:I/N:NAME the item being copied now (I of N items)
 *   c          cancelled                           done:N    finished, N didn't work
 * Cancel: the child and what it runs are one process group, all of it stops; the item being
 * copied just then is taken away again, unless it was there before (a folder merged into one of
 * yours: nothing of yours goes), or is finished, or isn't all in its old place any more (mv to
 * another disk copies, then deletes: from then on the copy is the only one). */
typedef struct Job {
    int fd;
    pid_t pid;
    char what[200];
    int failed;                     /* "done:N" (-1: not said yet) */
    const char *why;                /* a guess for the message when some didn't work */
    long long total, done;          /* bytes (0 total: unknown, the steps count instead) */
    int steps, steps_done, cancelled;
    int item, items;                /* "n:I/N:NAME": which item of how many, and its name */
    char cur[256];
    char line[PATH_MAX + 16];       /* a line not complete yet */
    size_t line_len;
    char **fails;
    int n_fails;
    struct Job *next;
} Job;

static Job *JOBS;                   /* running, the newest first */

int ops_jobs(char *label, size_t n, double *frac)
{
    if (!JOBS)
        return 0;
    Job *j = JOBS;
    double f = j->total > 0 ? (double) j->done / (double) j->total
             : j->steps > 0 ? (double) j->steps_done / (double) j->steps : -1;
    if (f > 1)
        f = 1;
    *frac = f;
    int more = 0;
    for (Job *o = JOBS->next; o; o = o->next)
        more++;
    if (j->total > 0 && *j->cur) {     /* as millerX: "Copying 3 items · video.mkv (2/3) · 1.2 GB of 4.0 GB" */
        char a[32], b[32];
        human_size(a, sizeof a, j->done < j->total ? j->done : j->total);
        human_size(b, sizeof b, j->total);
        /* TRANSLATORS: "Copying 3 items · video.mkv (2/3) · 1.2 GB of 4.0 GB" */
        snprintf(label, n, _("%s · %s (%d/%d) · %s of %s%s"), j->what, j->cur, j->item, j->items, a, b,
                 more ? _("  (and more)") : "");
    } else if (f >= 0)
        snprintf(label, n, "%s… %d %%%s", j->what, (int) (f * 100), more ? _("  (and more)") : "");
    else
        snprintf(label, n, "%s…%s", j->what, more ? _("  (and more)") : "");
    return 1 + more;
}

void ops_job_cancel(void)
{
    if (JOBS && JOBS->pid > 0)
        kill(-JOBS->pid, SIGTERM);  /* the child and what it runs */
}

static void fails_answer(int button, const char *text, void *data)
{
    (void) button; (void) text; (void) data;
}

static void job_line(Job *j, const char *l)
{
    if (!strncmp(l, "t:", 2))
        j->total = atoll(l + 2);
    else if (!strncmp(l, "p:", 2))
        j->done = atoll(l + 2);
    else if (!strncmp(l, "s:", 2)) {
        j->steps_done = atoi(l + 2);
        const char *sl = strchr(l, '/');
        if (sl)
            j->steps = atoi(sl + 1);
    } else if (!strncmp(l, "n:", 2)) {
        const char *sl = strchr(l, '/'), *nm = sl ? strchr(sl, ':') : NULL;
        j->item = atoi(l + 2);
        j->items = sl ? atoi(sl + 1) : 0;
        snprintf(j->cur, sizeof j->cur, "%s", nm ? nm + 1 : "");
    } else if (!strncmp(l, "f:", 2)) {
        j->fails = realloc(j->fails, sizeof *j->fails * (size_t) (j->n_fails + 1));
        j->fails[j->n_fails++] = strdup(l + 2);
    } else if (!strcmp(l, "c"))
        j->cancelled = 1;
    else if (!strncmp(l, "done:", 5))
        j->failed = atoi(l + 5);
}

/* why a source couldn't be read, as millerX says it (brobr, 0.8.8/0.9.0): the first folder up the
 * path we may look at is the one that shuts us out; "" when that isn't it (the disk full, …) */
static void why_unreadable(const char *src, char *out, size_t n)
{
    struct stat st;
    out[0] = 0;
    if (!src || !*src || lstat(src, &st) == 0 || errno != EACCES)
        return;
    if (geteuid() == 0) {
        snprintf(out, n, "%s", _("root may not read it: it is on a mount that only its own user may open "
                                 "(sshfs, a phone, a network share). Copy it in a normal millerSX window."));
        return;
    }
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", src);
    for (;;) {
        char *slash = strrchr(dir, '/');
        if (!slash)
            return;
        if (slash == dir) {
            dir[1] = 0;
        } else {
            *slash = 0;
        }
        if (lstat(dir, &st) == 0 || !strcmp(dir, "/"))
            break;
    }
    if (st.st_uid == 0)
        snprintf(out, n, _("You may not read it: %s belongs to root. Copy it in a millerSX window opened as root."), dir);
    else if (st.st_uid == getuid())
        snprintf(out, n, _("You may not read it: %s is yours, but its permissions shut you out."), dir);
    else {
        struct passwd *pw = getpwuid(st.st_uid);
        snprintf(out, n, _("You may not read it: %s belongs to %s."), dir,
                 pw && pw->pw_name ? pw->pw_name : _("another user"));
    }
}

static void job_done(SxApp *app, void *data)
{
    Job *j = data;
    char buf[4096];
    ssize_t k = read(j->fd, buf, sizeof buf);
    if (k > 0) {
        for (ssize_t i = 0; i < k; i++) {
            if (buf[i] == '\n' || j->line_len + 1 >= sizeof j->line) {
                j->line[j->line_len] = 0;
                job_line(j, j->line);
                j->line_len = 0;
            } else {
                j->line[j->line_len++] = buf[i];
            }
        }
        files_jobs_changed();
        return;
    }
    if (j->line_len) {                  /* the last words, without their newline */
        j->line[j->line_len] = 0;
        job_line(j, j->line);
    }
    sx_unwatch(app, j->fd);
    close(j->fd);
    /* the child says how it went in the pipe: its exit status is lost (SIGCHLD is ignored, so
     * nothing waits for it); no word at all, it died on the way */
    waitpid(j->pid, NULL, WNOHANG);
    for (Job **pp = &JOBS; *pp; pp = &(*pp)->next)
        if (*pp == j) {
            *pp = j->next;
            break;
        }
    int failed = j->cancelled ? 0 : j->failed < 0 ? 1 : j->failed;
    /* GLib-less, but the same riddle: cp only says "Permission denied". Where the source itself
     * can't be read, say whose folder it is (the first such one says it for all) */
    char why_read[600] = "";
    for (int i = 0; !j->cancelled && i < j->n_fails && !*why_read; i++)
        why_unreadable(j->fails[i], why_read, sizeof why_read);
    if (*why_read)
        j->why = why_read;
    char m[800];
    if (j->cancelled)
        snprintf(m, sizeof m, _("%s: cancelled."), j->what);
    else if (failed)
        snprintf(m, sizeof m, _("%s: %d didn't work (%s)."), j->what, failed,
                 j->why ? j->why : _("no permission, or the disk is full?"));
    else
        snprintf(m, sizeof m, _("%s: done."), j->what);
    files_message(m);
    if (!j->cancelled && j->n_fails) {  /* which ones: in a window, not just a number */
        char list[4096];
        int len = snprintf(list, sizeof list, _("%s: these didn't work (%s):\n"),
                           j->what, j->why ? j->why : _("no permission, or the disk is full?"));
        for (int i = 0; i < j->n_fails && i < 20 && len < (int) sizeof list - 300; i++)
            len += snprintf(list + len, sizeof list - (size_t) len, "\n%s", sx_base_name(j->fails[i]));   /* its name */
        if (j->n_fails > 20 && len < (int) sizeof list)
            snprintf(list + len, sizeof list - (size_t) len, _("\n… and %d more"), j->n_fails - 20);
        static const char *const B[] = { N_("Close") };
        ops_ask(_("Some didn't work"), list, NULL, 0, B, 1, fails_answer, NULL);
    }
    for (int i = 0; i < j->n_fails; i++)
        free(j->fails[i]);
    free(j->fails);
    files_reload_all();
    trash_refresh();
    files_jobs_changed();
    free(j);
}

static Job *job_new(const char *what, int fd, pid_t pid)
{
    Job *j = calloc(1, sizeof *j);
    j->failed = -1;
    j->fd = fd;
    j->pid = pid;
    snprintf(j->what, sizeof j->what, "%s", what);
    j->next = JOBS;
    JOBS = j;
    sx_watch(A, j->fd, job_done, j);
    files_jobs_changed();
    return j;
}

/* a job: every step in a child of ours; the window keeps going and is told at the end.
 * steps: argv lists, one after the other; src/dst for the ones that copy (their size is watched) */
typedef struct {
    char **argv;                    /* NULL-terminated */
    char *src, *dst;                /* copying (cp, mv to another disk): from, to */
    unsigned hash;                  /* of dst, for in_steps */
    int dst_was;                    /* dst was there before (a merge): never taken away */
    int needs_prev;                 /* only when the step before worked (a merge's rm after its cp) */
} Step;

static long long tree_bytes(const char *path);
static int all_still_there(const char *src, const char *copy);

static volatile sig_atomic_t STOP;
static void on_stop(int sig)
{
    (void) sig;
    STOP = 1;
}

static void say(int fd, const char *fmt, ...)
{
    char b[PATH_MAX + 32];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    if (n > (int) sizeof b - 2)
        n = (int) sizeof b - 2;
    b[n++] = '\n';
    if (write(fd, b, (size_t) n) < 0)
        _exit(1);
}

static void start_job(const char *what, Step *steps, int n)
{
    int pp[2];
    if (pipe(pp))
        return;
    pid_t p = fork();
    if (p == 0) {
        close(pp[0]);
        setpgid(0, 0);                  /* Cancel stops this child and what it runs, together */
        signal(SIGCHLD, SIG_DFL);
        struct sigaction sa = { .sa_handler = on_stop };
        sigaction(SIGTERM, &sa, NULL);
        int fd = pp[1], failed = 0;
        long long total = 0, done = 0, *size = calloc((size_t) n, sizeof *size);
        for (int i = 0; i < n; i++)
            if (steps[i].src && steps[i].dst)
                total += size[i] = tree_bytes(steps[i].src);
        say(fd, "t:%lld", total);
        int items = 0, item = 0;
        for (int i = 0; i < n; i++)
            items += steps[i].src && steps[i].dst;
        int prev_failed = 0;
        for (int i = 0; i < n && !STOP; i++) {
            if (steps[i].needs_prev && prev_failed) {   /* the copy didn't all arrive: the source stays */
                say(fd, "s:%d/%d", i + 1, n);
                continue;
            }
            if (steps[i].src && steps[i].dst && !steps[i].dst_was && ops_taken(steps[i].dst)) {
                /* free when it was planned, taken now (another program; or FAT, where A.txt is a.txt):
                 * nobody was asked about it, so it isn't replaced */
                prev_failed = 1, failed++;
                say(fd, "f:%s", steps[i].src);
                say(fd, "s:%d/%d", i + 1, n);
                continue;
            }
            if (steps[i].src && steps[i].dst) {
                const char *b = strrchr(steps[i].src, '/');
                char shown[256];            /* one line per message: a line break in a name is shown as ? */
                snprintf(shown, sizeof shown, "%s", b ? b + 1 : steps[i].src);
                for (char *c = shown; *c; c++)
                    if (*c == '\n' || *c == '\r')
                        *c = '?';
                say(fd, "n:%d/%d:%s", ++item, items, shown);
            }
            pid_t q = fork();
            if (q == 0) {
                int nul = open("/dev/null", O_RDWR);
                if (nul >= 0) {
                    dup2(nul, 0);
                    dup2(nul, 1);
                    dup2(nul, 2);
                }
                signal(SIGTERM, SIG_DFL);
                execvp(steps[i].argv[0], steps[i].argv);
                _exit(127);
            }
            int st = 0, ended = 0;
            useconds_t nap = 2000;          /* longer each time: a rename is done at once, a copy takes its time */
            while (q > 0 && !ended) {
                pid_t r = waitpid(q, &st, WNOHANG);
                if (r == q || r < 0) {
                    ended = 1;
                    break;
                }
                if (STOP) {
                    kill(q, SIGTERM);
                    waitpid(q, &st, 0);
                    break;
                }
                if (nap == 300000 && steps[i].src && steps[i].dst && !steps[i].dst_was) {   /* how far: the copy's size */
                    long long now = tree_bytes(steps[i].dst);
                    say(fd, "p:%lld", done + (now < size[i] ? now : size[i]));
                }
                usleep(nap);
                nap = nap * 2 < 300000 ? nap * 2 : 300000;
            }
            if (STOP) {                 /* the one half done goes again (if it's ours alone, and all of it
                                         * is still where it came from) */
                int whole = q > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0;
                if (!whole && steps[i].src && steps[i].dst && !steps[i].dst_was &&
                    all_still_there(steps[i].src, steps[i].dst)) {
                    char *rm[] = { "rm", "-rf", "--", steps[i].dst, NULL };
                    pid_t c = fork();
                    if (c == 0) {
                        execvp("rm", rm);
                        _exit(127);
                    }
                    if (c > 0)
                        waitpid(c, NULL, 0);
                }
                say(fd, "c");
                _exit(0);
            }
            prev_failed = q <= 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0;
            if (prev_failed) {
                failed++;
                const char *who = steps[i].src;
                if (!who)                   /* rm -rf -- PATH, ln -s -- A B: its path */
                    for (char **a = steps[i].argv; *a; a++)
                        who = *a;
                say(fd, "f:%s", who ? who : "?");
            }
            done += size[i];
            say(fd, "p:%lld", done);
            say(fd, "s:%d/%d", i + 1, n);
        }
        if (STOP) {
            say(fd, "c");
            _exit(0);
        }
        say(fd, "done:%d", failed);
        _exit(failed > 125 ? 125 : failed);
    }
    close(pp[1]);
    if (p < 0) {
        close(pp[0]);
        return;
    }
    setpgid(p, p);                      /* (the child does it too; whichever comes first) */
    fcntl(pp[0], F_SETFD, FD_CLOEXEC);
    Job *j = job_new(what, pp[0], p);
    j->steps = n;
    char m[260];
    snprintf(m, sizeof m, "%s…", what);
    files_message(m);
}

/* in the child of ops_start_fn: the job's pipe, for ops_child_fail and ops_child_step */
static int CHILD_FD = -1;

void ops_child_fail(const char *path)
{
    if (CHILD_FD >= 0)
        say(CHILD_FD, "f:%s", path);
}

void ops_child_cancelled(void)
{
    if (CHILD_FD >= 0 && write(CHILD_FD, "c\n", 2) < 0)
        _exit(1);
}

void ops_child_step(long i, long n)
{
    if (CHILD_FD >= 0)
        say(CHILD_FD, "s:%ld/%ld", i, n);
}

/* a job that is a function of ours (archive.c), in a child: what it returns is how many failed */
void ops_start_fn(const char *what, int (*fn)(void *data), void *data)
{
    ops_start_fn_why(what, _("unreadable, a name leading outside, or a file that's there already"), fn, data);
}

/* the same, with the guess shown when some didn't work */
void ops_start_fn_why(const char *what, const char *why, int (*fn)(void *data), void *data)
{
    int pp[2];
    if (pipe(pp))
        return;
    pid_t p = fork();
    if (p == 0) {
        close(pp[0]);
        setpgid(0, 0);                  /* Cancel stops it */
        signal(SIGCHLD, SIG_DFL);
        CHILD_FD = pp[1];
        int failed = fn(data);
        if (failed < 0)
            failed = 1;
        char word[32];
        int len = snprintf(word, sizeof word, "done:%d", failed);
        if (write(pp[1], word, (size_t) len) < 0)
            _exit(1);
        _exit(failed > 125 ? 125 : failed);
    }
    close(pp[1]);
    if (p < 0) {
        close(pp[0]);
        return;
    }
    setpgid(p, p);
    fcntl(pp[0], F_SETFD, FD_CLOEXEC);
    Job *j = job_new(what, pp[0], p);
    j->why = why;
    char m[260];
    snprintf(m, sizeof m, "%s…", what);
    files_message(m);
}

/* "name (2).ext" in dir, the first one free (for archive.c) */
int ops_free_name(char *out, size_t n, const char *dir, const char *name)
{
    if (!join(out, n, dir, name)) {
        *out = 0;
        return 0;
    }
    if (ops_taken(out))
        free_name(out, n, dir, name);
    return *out != 0;
}

/* a command's words, ending with NULL */
static char **argv_of(const char *first, ...)
{
    char **out = calloc(16, sizeof *out);
    va_list ap;
    va_start(ap, first);
    int k = 0;
    for (const char *w = first; w && k < 15; w = va_arg(ap, const char *))
        out[k++] = strdup(w);
    va_end(ap);
    return out;
}

/* a step before this one puts something there already (two of the same name in one paste) */
static unsigned hash_of(const char *s)
{
    unsigned h = 5381;
    while (*s)
        h = h * 33 + (unsigned char) *s++;
    return h;
}

static int in_steps(const Step *s, int n, const char *to)
{
    unsigned h = hash_of(to);           /* (ten thousand files: each looks at all before it) */
    for (int i = 0; i < n; i++)
        if (s[i].hash == h && s[i].dst && !strcmp(s[i].dst, to))
            return 1;
    return 0;
}

static void free_steps(Step *s, int n)
{
    for (int i = 0; i < n; i++) {
        free(s[i].src);
        free(s[i].dst);
        for (char **a = s[i].argv; a && *a; a++)
            free(*a);
        free(s[i].argv);
    }
    free(s);
}

/* ---- paste ---- */
enum { SKIP, KEEP_BOTH, REPLACE };

typedef struct {
    int cut;
    char dest[PATH_MAX];
    char **src;
    int n;
    int *how;                       /* each one's answer (-1: not asked, or no clash) */
    int at;                         /* the one being asked about */
    int all;                        /* "do this for the rest too": the answer, else -1 */
} Paste;

static void free_paste(Paste *p)
{
    for (int i = 0; i < p->n; i++)
        free(p->src[i]);
    free(p->src);
    free(p->how);
    free(p);
}

static void do_paste(Paste *p)
{
    Step *steps = calloc((size_t) p->n * 2 + 1, sizeof *steps);
    int ns = 0, count = 0;
    char last[NAME_MAX + 1] = "";
    for (int i = 0; i < p->n; i++) {
        const char *src = p->src[i];
        char to[PATH_MAX];
        if (!join(to, sizeof to, p->dest, sx_base_name(src))) {
            message(_("\"%s\" makes a path too long there."), sx_base_name(src), NULL);
            continue;
        }
        /* into itself or onto itself: refused */
        size_t sl = strlen(src);
        if (!strcmp(src, to) && !p->cut) {
            free_name(to, sizeof to, p->dest, sx_base_name(src));   /* a copy beside it */
        } else if (!strcmp(src, to)) {
            continue;                   /* cut and pasted where it is: nothing to do */
        } else if (!strncmp(p->dest, src, sl) && (p->dest[sl] == '/' || !p->dest[sl])) {
            message(_("%s can't go into itself."), sx_base_name(src), NULL);
            continue;
        }
        int exists = ops_taken(to), how = p->how && p->how[i] >= 0 ? p->how[i] : REPLACE;
        if (exists && how == SKIP)
            continue;
        if (exists && how == KEEP_BOTH)
            free_name(to, sizeof to, p->dest, sx_base_name(src)), exists = 0;
        if (in_steps(steps, ns, to)) {      /* both stay, whatever was said about the one that's there */
            char base[PATH_MAX];
            int k = 2;
            for (exists = 0; k < 10000; k++) {
                number_name(base, sizeof base, sx_base_name(src), k);
                if (!join(to, sizeof to, p->dest, base))
                    *to = 0;
                if (!*to || (!ops_taken(to) && !in_steps(steps, ns, to)))
                    break;
            }
            if (k == 10000)
                *to = 0;
        }
        if (!*to) {                         /* no free name fits: this one stays where it is */
            message(_("\"%s\" makes a path too long there."), sx_base_name(src), NULL);
            continue;
        }
        struct stat st;
        int dir = stat(src, &st) == 0 && S_ISDIR(st.st_mode);
        if (!p->cut) {
            /* -T: the folder's contents into the one that's there (merged), not a folder inside it.
             * --remove-destination: what is replaced goes first, so a link there (notes.txt ->
             * ~/.bashrc, a merged folder's too) is replaced itself, never written through (security
             * review) */
            steps[ns].src = strdup(src), steps[ns].dst = strdup(to), steps[ns].hash = hash_of(to),
                steps[ns].dst_was = exists;
            steps[ns++].argv = argv_of("cp", "-a", "--reflink=auto", "--remove-destination", "-T", "--", src, to, NULL);
        } else if (exists && dir) {
            /* a folder onto a folder: merged by copying, then the source goes */
            steps[ns].src = strdup(src), steps[ns].dst = strdup(to), steps[ns].hash = hash_of(to),
                steps[ns].dst_was = 1;
            steps[ns++].argv = argv_of("cp", "-a", "--reflink=auto", "--remove-destination", "-T", "--", src, to, NULL);
            steps[ns].needs_prev = 1;       /* a copy that failed half-way: nothing of the source goes */
            steps[ns++].argv = argv_of("rm", "-rf", "--", src, NULL);
        } else {
            /* to another disk mv copies (its size is watched); on the same one it's a rename */
            steps[ns].src = strdup(src), steps[ns].dst = strdup(to), steps[ns].hash = hash_of(to),
                steps[ns].dst_was = exists;
            steps[ns++].argv = argv_of("mv", "-f", "-T", "--", src, to, NULL);
        }
        snprintf(last, sizeof last, "%.*s", (int) sizeof last - 1, sx_base_name(to));   /* shown */
        count++;
    }
    if (ns) {
        char what[200];
        snprintf(what, sizeof what, p->cut ? ngettext("Moving %d item", "Moving %d items", (unsigned long) count)
                                           : ngettext("Copying %d item", "Copying %d items", (unsigned long) count), count);
        start_job(what, steps, ns);
    }
    free_steps(steps, ns);
    free_paste(p);
}

static void next_clash(Paste *p);

static void paste_answer(int button, const char *text, void *data)
{
    (void) text;
    Paste *p = data;
    if (button <= 0) {                  /* Cancel, Escape: nothing is pasted (millerX) */
        files_message(_("Nothing pasted."));
        free_paste(p);
        return;
    }
    /* the buttons: Cancel, Replace (Merge), Skip, Keep both */
    int how = button == 1 ? REPLACE : button == 2 ? SKIP : KEEP_BOTH;
    p->how[p->at] = how;
    if (ASK_CHECKED)
        p->all = how;
    p->at++;
    next_clash(p);
}

/* the next name that's taken there: asked about, one at a time (or as the rest was told) */
static void next_clash(Paste *p)
{
    for (; p->at < p->n; p->at++) {
        const char *src = p->src[p->at];
        char to[PATH_MAX];
        if (!join(to, sizeof to, p->dest, sx_base_name(src)) || !strcmp(to, src) || !ops_taken(to))
            continue;
        if (p->all >= 0) {
            p->how[p->at] = p->all;
            continue;
        }
        int left = 0;                   /* clashes after this one: the tick box only then */
        for (int k = p->at + 1; k < p->n; k++) {
            char t2[PATH_MAX];
            left += join(t2, sizeof t2, p->dest, sx_base_name(p->src[k])) && strcmp(t2, p->src[k]) && ops_taken(t2);
        }
        struct stat a, b;
        int merge = stat(src, &a) == 0 && stat(to, &b) == 0 && S_ISDIR(a.st_mode) && S_ISDIR(b.st_mode);
        char q[NAME_MAX + 300];
        snprintf(q, sizeof q, merge ? _("The folder \u201c%s\u201d is already here. Merge them (what's in both is replaced), "
                                      "skip it, or keep both?")
                                    : _("\u201c%s\u201d is already here. Replace it, skip it, or keep both?"),
                 sx_base_name(src));
        /* Enter: Keep both, the one that loses nothing */
        static const char *const BF[] = { N_("Cancel"), N_("Replace"), N_("Skip"), N_("Keep both") },
                                 *const BM[] = { N_("Cancel"), N_("Merge"), N_("Skip"), N_("Keep both") };
        if (left) {
            char tick[64];
            snprintf(tick, sizeof tick, _("Do this for the other %d too"), left);
            ask_ticked(_("Already here"), q, tick, merge ? BM : BF, 4, paste_answer, p);
        } else {
            ask(_("Already here"), q, NULL, 0, merge ? BM : BF, 4, paste_answer, p);
        }
        return;
    }
    do_paste(p);
}

static void transfer(Paste *p);

/* Paste as link: a link to each, where a paste would put it (Link here's way: a free name if taken) */
static void got_links(const char *files, void *data)
{
    (void) data;
    if (!files) {
        files_message(_("Nothing to paste: copy or cut files first."));
        return;
    }
    char dest[PATH_MAX];
    if (files_selected_is_dir())
        files_selected_path(dest, sizeof dest);
    else
        files_current_folder(dest, sizeof dest);
    if (!strncmp(dest, "trash:", 6)) {
        files_message(_("Links can't go into the trash."));
        return;
    }
    char **v = NULL;
    int n = 0, cap = 0;
    for (const char *l = strchr(files, '\n'); l && l[1];) {
        const char *e = strchr(l + 1, '\n');
        if (n == cap) {
            char **nv = realloc(v, sizeof *v * (size_t) (cap = cap ? cap * 2 : 8));
            if (!nv)
                break;
            v = nv;
        }
        v[n++] = strndup(l + 1, e ? (size_t) (e - l - 1) : strlen(l + 1));
        l = e;
    }
    if (n)
        ops_link_into(v, n, dest);
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

static void got_files(const char *files, void *data)
{
    (void) data;
    if (!files) {
        files_message(_("Nothing to paste: copy or cut files first."));
        return;
    }
    Paste *p = calloc(1, sizeof *p);
    p->cut = !strncmp(files, "cut", 3);
    /* the picked folder receives it, else the column's folder */
    if (files_selected_is_dir())
        files_selected_path(p->dest, sizeof p->dest);
    else
        files_current_folder(p->dest, sizeof p->dest);
    if (!strncmp(p->dest, "trash:", 6)) {   /* pasted into the trash column: into the trash */
        int ok = 0, n = 0;
        for (const char *l = strchr(files, '\n'); l && l[1]; n++) {
            const char *e = strchr(l + 1, '\n');
            char *one = strndup(l + 1, e ? (size_t) (e - l - 1) : strlen(l + 1));
            ok += ops_to_trash(one) == 0;
            free(one);
            l = e;
        }
        message(ok == n ? "%s" : _("Only some went to the trash.%s"), ok == n ? _("In the trash.") : "", NULL);
        files_reload_all();
        files_trash_changed();
        free(p);
        return;
    }
    int cap = 8;
    p->src = calloc((size_t) cap, sizeof *p->src);
    for (const char *l = strchr(files, '\n'); l && l[1];) {
        const char *e = strchr(l + 1, '\n');
        size_t k = e ? (size_t) (e - l - 1) : strlen(l + 1);
        if (p->n == cap)
            p->src = realloc(p->src, sizeof *p->src * (size_t) (cap *= 2));
        p->src[p->n++] = strndup(l + 1, k);
        l = e;
    }
    transfer(p);
}

/* copy or move p's files into p->dest: a name taken there is asked about, each one (Cancel,
 * Replace or Merge, Skip, Keep both; "do this for the rest too"), as millerX */
static void transfer(Paste *p)
{
    p->how = malloc(sizeof *p->how * (size_t) (p->n ? p->n : 1));
    for (int i = 0; i < p->n; i++)
        p->how[i] = -1;
    p->at = 0;
    p->all = -1;
    next_clash(p);
}

/* dropped files (main.c): copied or moved into dest, as a paste */
void ops_transfer(char *const *paths, int n, const char *dest, int move)
{
    if (n <= 0)
        return;
    Paste *p = calloc(1, sizeof *p);
    p->cut = move;
    snprintf(p->dest, sizeof p->dest, "%s", dest);
    p->src = calloc((size_t) n, sizeof *p->src);
    for (int i = 0; i < n; i++)
        p->src[p->n++] = strdup(paths[i]);
    transfer(p);
}

/* links to them in dest (Ctrl+Shift, as other file managers); a name taken: "name (2)" */
void ops_link_into(char *const *paths, int n, const char *dest)
{
    Step *steps = calloc((size_t) n + 1, sizeof *steps);
    int ns = 0;
    for (int i = 0; i < n; i++) {
        char to[PATH_MAX];
        if (!join(to, sizeof to, dest, sx_base_name(paths[i]))) {
            message(_("\"%s\" makes a path too long there."), sx_base_name(paths[i]), NULL);
            continue;
        }
        if (ops_taken(to))
            free_name(to, sizeof to, dest, sx_base_name(paths[i]));
        if (!*to)
            continue;
        steps[ns++].argv = argv_of("ln", "-s", "--", paths[i], to, NULL);
    }
    if (ns)
        start_job(ns == 1 ? _("Linking 1 item") : _("Linking items"), steps, ns);
    free_steps(steps, ns);
}

/* the freedesktop trash: libslynx's (lib/trash.c), shared with slynxedit */
static int to_trash(const char *path)
{
    return sx_trash(path);
}

/* ---- delete for good, rename, new folder ---- */
static void failed_in(const char *what, const char *dir, int err);

static void delete_answer(int button, const char *text, void *data)
{
    (void) text;
    char *path = data;
    if (button == 1) {
        Step *s = calloc(1, sizeof *s);
        s[0].argv = argv_of("rm", "-rf", "--", path, NULL);
        char what[300];
        snprintf(what, sizeof what, _("Deleting %.200s"), sx_base_name(path));
        start_job(what, s, 1);
        free_steps(s, 1);
    }
    free(path);
}

typedef struct {
    char **v;
    int n;
} Many;

static void delete_many_answer(int button, const char *text, void *data)
{
    (void) text;
    Many *m = data;
    if (button == 1) {
        char what[64];
        snprintf(what, sizeof what, _("Deleting %d items"), m->n);
        ops_delete_paths(what, m->v, m->n);
    }
    files_free_paths(m->v, m->n);
    free(m);
}

static void rename_answer(int button, const char *text, void *data)
{
    char *path = data;
    if (button == 1 && *text && strcmp(text, sx_base_name(path))) {
        char dir[PATH_MAX], to[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", path);
        char *s = strrchr(dir, '/');
        if (s == dir)
            dir[1] = 0;
        else if (s)
            *s = 0;
        int fits = join(to, sizeof to, dir, text);
        if (!fits)
            message(_("\"%s\" makes a path too long there."), text, NULL);
        else if (strchr(text, '/') || !strcmp(text, ".") || !strcmp(text, ".."))
            message(_("\"%s\" can't be a name (no / in names)."), text, NULL);
        else if (ops_taken(to))
            message(_("\"%s\" is already there: nothing renamed."), text, NULL);
        else if (renameat2(AT_FDCWD, path, AT_FDCWD, to, RENAME_NOREPLACE) != 0 &&
                 (errno != EINVAL || rename(path, to) != 0))   /* EINVAL: a disk without NOREPLACE */
            failed_in(_("Couldn't rename it"), dir, errno);
        else
            files_pick_name(text);
    }
    free(path);
}

/* not allowed there: said, and (as millerX) the folder offered as root, where it can be done */
static char ROOT_DIR[PATH_MAX];

static void root_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        root_open(A, ROOT_DIR);
}

static void failed_in(const char *what, const char *dir, int err)
{
    if ((err == EACCES || err == EPERM) && root_offered()) {
        snprintf(ROOT_DIR, sizeof ROOT_DIR, "%s", dir);
        char q[600];
        snprintf(q, sizeof q, _("%s: no permission here. Open this folder as root (root password) "
                              "to do it there?"), what);
        static const char *const B[] = { N_("Cancel"), N_("Open as root…") };
        ask(_("No permission"), q, NULL, 0, B, 2, root_answer, NULL);
    } else {
        char m[600];
        snprintf(m, sizeof m, "%s: %s.", what, strerror(err));
        files_message(m);
    }
}

static void newdir_answer(int button, const char *text, void *data)
{
    char *dir = data;
    if (button == 1 && *text) {
        char p[PATH_MAX];
        int fits = join(p, sizeof p, dir, text);
        if (!fits)
            message(_("\"%s\" makes a path too long there."), text, NULL);
        else if (strchr(text, '/'))
            message(_("\"%s\" can't be a name (no / in names)."), text, NULL);
        else if (mkdir(p, 0755) != 0) {
            if (errno == EEXIST)
                message(_("\"%s\" is already there."), text, NULL);
            else
                failed_in(_("Couldn't make the folder"), dir, errno);
        }
        else
            files_pick_name(text);
    }
    free(dir);
}

static void newfile_answer(int button, const char *text, void *data)
{
    char *dir = data;
    if (button == 1 && *text) {
        char p[PATH_MAX];
        int fits = join(p, sizeof p, dir, text);
        int fd = -1;
        if (!fits)
            message(_("\"%s\" makes a path too long there."), text, NULL);
        else if (strchr(text, '/'))
            message(_("\"%s\" can't be a name (no / in names)."), text, NULL);
        else if ((fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0) {
            if (errno == EEXIST)
                message(_("\"%s\" is already there."), text, NULL);
            else
                failed_in(_("Couldn't make the file"), dir, errno);
        }
        else {
            close(fd);
            files_pick_name(text);
        }
    }
    free(dir);
}

/* an empty file in the folder you're in (millerX's New file…) */
void ops_new_file(void)
{
    char p[PATH_MAX];
    files_current_folder(p, sizeof p);
    static const char *const B[] = { N_("Cancel"), N_("Make") };
    ask(_("New file"), _("A new, empty file here, named:"), _("New File"), -1, B, 2, newfile_answer, strdup(p));
}

int ops_key(KeySym ks, unsigned state)
{
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    char p[PATH_MAX];
    if (ctrl && shift && (ks == XK_N || ks == XK_n)) {
        files_current_folder(p, sizeof p);
        static const char *const B[] = { N_("Cancel"), N_("Make") };
        ask(_("New folder"), _("A new folder here, named:"), _("New folder"), -1, B, 2, newdir_answer, strdup(p));
        return 1;
    }
    if (ctrl && !shift && (ks == XK_c || ks == XK_x || ks == XK_C || ks == XK_X)) {
        char **v;
        int n = files_selected_paths(&v), cut = ks == XK_x || ks == XK_X;
        sx_clip_set_files(A, (const char *const *) v, n, cut);
        char what[64];
        snprintf(what, sizeof what, _("%d items"), n);
        message(cut ? _("Cut %s: paste it where it should go.") : _("Copied %s."), n > 1 ? what : sx_base_name(v[0]), NULL);
        files_free_paths(v, n);
        return 1;
    }
    if (ctrl && !shift && (ks == XK_v || ks == XK_V)) {
        sx_clip_get_files(A, got_files, NULL);
        return 1;
    }
    if (ctrl && shift && (ks == XK_v || ks == XK_V)) {     /* Paste as link */
        sx_clip_get_files(A, got_links, NULL);
        return 1;
    }
    if (ctrl)
        return 0;
    if (ks == XK_Delete || ks == XK_KP_Delete) {
        char **v;
        int n = files_selected_paths(&v);
        if (n > 1) {                    /* several: the same, for each */
            if (shift) {
                char q[200];
                snprintf(q, sizeof q, _("Delete these %d items for good? They don't go to the trash."), n);
                static const char *const B[] = { N_("Cancel"), N_("Delete") };
                Many *m = calloc(1, sizeof *m);
                m->v = v, m->n = n;
                ask_full(_("Delete permanently"), q, NULL, 0, B, 2, delete_many_answer, m, 1);
                return 1;
            }
            int ok = 0;
            for (int i = 0; i < n; i++)
                ok += to_trash(v[i]) == 0;
            char what[64];
            if (ok == n)
                snprintf(what, sizeof what, _("%d items"), n);
            else
                snprintf(what, sizeof what, _("%d of %d items"), ok, n);
            message(ok == n ? _("%s are in the trash.") : _("Only %s went to the trash."), what, NULL);
            files_free_paths(v, n);
            files_reload_all();
            trash_net_look();           /* on a network disk: into its own trash, the toolbar's cat looks */
            return 1;
        }
        snprintf(p, sizeof p, "%s", v[0]);  /* the marked one, also with the keyboard on another; else that one */
        files_free_paths(v, n);
        if (!strcmp(p, "/"))
            return 1;
        if (shift) {
            char q[PATH_MAX + 100];
            snprintf(q, sizeof q, _("Delete \"%s\" for good? It doesn't go to the trash."), sx_base_name(p));
            static const char *const B[] = { N_("Cancel"), N_("Delete") };
            ask_full(_("Delete permanently"), q, NULL, 0, B, 2, delete_answer, strdup(p), 1);
        } else if (to_trash(p) == 0) {
            message(_("%s is in the trash."), sx_base_name(p), NULL);
            files_reload_all();
            trash_net_look();
        } else {                        /* no trash there (a stick, a share): for good, after asking */
            char q[PATH_MAX + 200];
            snprintf(q, sizeof q, _("\"%s\" can't go to the trash (%s). Delete it permanently instead?"), sx_base_name(p),
                     strerror(errno));
            static const char *const B[] = { N_("Cancel"), N_("Delete permanently") };
            ask_full(_("Can't go to the trash"), q, NULL, 0, B, 2, delete_answer, strdup(p), 1);
        }
        return 1;
    }
    if (ks == XK_F2) {
        char **v;
        int n = files_selected_paths(&v);
        snprintf(p, sizeof p, "%s", v[0]);  /* the marked one, as Delete */
        files_free_paths(v, n);
        if (n > 1) {
            message(_("Rename one at a time: %s."), _("click just one first"), NULL);
            return 1;
        }
        struct stat st;
        int dir = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
        static const char *const B[] = { N_("Cancel"), N_("Rename") };
        /* the name without its ending selected (photo of photo.jpg); a folder's whole name */
        const char *b = sx_base_name(p), *dot = strrchr(b, '.');
        int upto = !dir && dot && dot != b ? (int) (dot - b) : -1;
        ask(_("Rename"), _("New name:"), b, upto, B, 2, rename_answer, strdup(p));
        return 1;
    }
    return 0;
}

/* ---- for trash.c and places.c ---- */
void ops_ask_danger(const char *title, const char *text, const char *const *buttons, int n,
                    void (*cb)(int button, const char *text, void *data), void *data)
{
    ask_full(title, text, NULL, 0, buttons, n, cb, data, 1);
}

void ops_ask(const char *title, const char *text, const char *entry, int select_to, const char *const *buttons,
             int n, void (*cb)(int button, const char *text, void *data), void *data)
{
    ask(title, text, entry, select_to, buttons, n, cb, data);
}

int ops_to_trash(const char *path)
{
    return to_trash(path);
}

int ops_mkdirs(const char *path)
{
    return sx_mkdirs(path, (int) (0755));
}

/* gone for good, in the background: every path with rm -rf */
void ops_delete_paths(const char *what, char *const *paths, int n)
{
    if (n <= 0)
        return;
    Step *s = calloc((size_t) n, sizeof *s);
    for (int i = 0; i < n; i++)
        s[i].argv = argv_of("rm", "-rf", "--", paths[i], NULL);
    start_job(what, s, n);
    free_steps(s, n);
}

void ops_init(SxApp *app)
{
    A = app;
}

/* bytes in a file or a folder tree (links not followed) */
#include <ftw.h>
static long long TREE_SUM;
static int tree_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void) p; (void) f;
    if (flag == FTW_F)
        TREE_SUM += st->st_size;
    return 0;
}

static long long tree_bytes(const char *path)
{
    TREE_SUM = 0;
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    if (!S_ISDIR(st.st_mode))
        return S_ISREG(st.st_mode) ? st.st_size : 0;
    nftw(path, tree_one, 16, FTW_PHYS);
    return TREE_SUM;
}

/* everything the copy has is still in the source: the copy may go. A missing one: mv is past its
 * copying and deletes the source already */
static size_t COPY_LEN;
static const char *COPY_OF;

static int one_there(const char *path, const struct stat *st, int kind, struct FTW *f)
{
    (void) st; (void) kind; (void) f;
    char from[PATH_MAX];
    struct stat s;
    return !sx_fitsn(from, sizeof from, "%s%s", COPY_OF, path + COPY_LEN) || lstat(from, &s) != 0;
}

static int all_still_there(const char *src, const char *copy)
{
    COPY_OF = src;
    COPY_LEN = strlen(copy);
    struct stat st;
    if (lstat(src, &st) != 0)
        return 0;
    if (lstat(copy, &st) != 0)
        return 0;                       /* nothing arrived: nothing to take away */
    return nftw(copy, one_there, 16, FTW_PHYS) == 0;
}
