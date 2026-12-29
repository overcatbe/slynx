/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-mount: network places as folders every program can open.
 *
 *   slynx-mount sftp://[user@]host[:port][/path]    mounts it, prints the folder
 *   slynx-mount --list                              what is mounted: folder TAB address
 *   slynx-mount --unmount FOLDER|ADDRESS            lets go of it
 *   slynx-mount --clean                             folders left over (a crash, a dead connection)
 *
 * It doesn't speak the protocols itself: it unites the tools that do, and does what is around them.
 * sftp: sshfs (FUSE, no root; stock Slackware), so your ssh keys, agent and ~/.ssh/config work as
 * they are. ssh's questions come up as slynx windows (ssh calls us back as its SSH_ASKPASS): a new
 * server's fingerprint (never accepted silently), a password or a key's passphrase. A password can
 * be remembered in the keyring (the Secret Service: slynx-keyring on slynx), never in a file and
 * never on a command line; one that turned out wrong is forgotten again.
 * Mounts live in $XDG_RUNTIME_DIR/slynx/net/<user@host>, 0700. Later: smb (step b), phones. */
#define _GNU_SOURCE
#include "slynx.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mntent.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void not_remembered(void);

typedef struct {
    char user[64], host[256], path[1024], share[128];
    int port, smb;                      /* smb: smb://[user@]host[:port]/share[/path] */
    int rsh;                            /* rsh://[user@]host[/path]: sftp over rsh, unencrypted */
} Url;

/* %20 and such, as a browser or a file manager writes them */
static void undo_percent(char *s)
{
    char *o = s;
    for (char *i = s; *i; i++) {
        unsigned v;
        if (*i == '%' && isxdigit((unsigned char) i[1]) && isxdigit((unsigned char) i[2]) && sscanf(i + 1, "%2x", &v) == 1 && v) {
            *o++ = (char) v;
            i += 2;
        } else {
            *o++ = *i;
        }
    }
    *o = 0;
}

static int ok_chars(const char *s, const char *extra)
{
    if (!*s || *s == '-')               /* never something ssh could take for an option */
        return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char) *s) && !strchr(extra, *s))
            return 0;
    return 1;
}

/* "." or "..": as a name it would be a folder above the mount (its folder is named after the
 * address: sftp://.. would mount over slynx's own runtime folder); in a path it walks out of the
 * mount, so a window would show a local folder as the server's (security review) */
static int dots(const char *s)
{
    return !strcmp(s, ".") || !strcmp(s, "..");
}

static int path_walks_out(const char *path)
{
    for (const char *p = path; *p;) {
        while (*p == '/')
            p++;
        const char *e = strchr(p, '/');
        size_t n = e ? (size_t) (e - p) : strlen(p);
        if ((n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.'))
            return 1;
        p += n;
    }
    return 0;
}

/* sftp://[user@]host[:port][/path]; 0 with why when it isn't one */
static int url_parse(const char *url, Url *u, const char **why)
{
    memset(u, 0, sizeof *u);
    u->smb = !strncmp(url, "smb://", 6);
    u->rsh = !strncmp(url, "rsh://", 6);
    if (strncmp(url, "sftp://", 7) && !u->smb && !u->rsh) {
        *why = _("Only sftp://, smb:// and rsh:// addresses, like sftp://you@server/folder or smb://server/share.");
        return 0;
    }
    const char *p = url + (u->smb || u->rsh ? 6 : 7), *slash = strchr(p, '/');
    char auth[512];
    snprintf(auth, sizeof auth, "%.*s", (int) (slash ? slash - p : (long) strlen(p)), p);
    snprintf(u->path, sizeof u->path, "%s", slash ? slash : "");  /* absolute, as GVfs has it; none: your home */
    char *at = strrchr(auth, '@'), *hp = auth;
    if ((at && (size_t) (at - auth) >= sizeof u->user) || strlen(at ? at + 1 : auth) >= sizeof u->host) {
        *why = _("That name or server is too long for an address.");   /* never cut short: another one */
        return 0;
    }
    if (at) {
        *at = 0;
        if (!sx_fits(u->user, "%s", auth)) {   /* a cut name is another account */
            *why = _("That name or server is too long.");
            return 0;
        }
        hp = at + 1;
    }                                   /* no user: ssh's config decides (sftp://myserver/ as `ssh myserver`) */
    char *colon = hp[0] == '[' ? strchr(hp, ']') : hp;  /* [v6::addr]:port */
    colon = colon ? strrchr(colon, ':') : NULL;
    if (colon) {
        *colon = 0;
        u->port = atoi(colon + 1);
        if (u->port <= 0 || u->port > 65535) {
            *why = _("That port isn't a number from 1 to 65535.");
            return 0;
        }
    }
    if (!sx_fits(u->host, "%s", hp)) {      /* a cut server name is another server */
        *why = _("That name or server is too long.");
        return 0;
    }
    if ((*u->user && !ok_chars(u->user, "._-")) ||
        (!ok_chars(u->host, ".-_") && !(u->host[0] == '[' && ok_chars(u->host + 1, ":]")))) {
        *why = _("That name or server has characters an address can't have.");
        return 0;
    }
    if (dots(u->user) || dots(u->host)) {
        *why = _("That name or server has characters an address can't have.");
        return 0;
    }
    if (strpbrk(u->path, "\n\r")) {
        *why = _("A folder name with a line break can't be reached.");
        return 0;
    }
    char decoded[sizeof u->path];        /* %2e%2e is .. too */
    snprintf(decoded, sizeof decoded, "%s", u->path);
    undo_percent(decoded);
    if (path_walks_out(u->path) || path_walks_out(decoded)) {
        *why = _("A folder in the address can't be . or .. (it would lead out of the server's folders).");
        return 0;
    }
    if (u->rsh && u->port) {
        *why = _("rsh always uses its own port; an rsh:// address has none.");
        return 0;
    }
    if (u->smb) {                       /* the first folder is the share, the rest is inside it */
        undo_percent(u->path);
        const char *sh = u->path + (u->path[0] == '/'), *end = strchr(sh, '/');
        snprintf(u->share, sizeof u->share, "%.*s", (int) (end ? end - sh : (long) strlen(sh)), sh);
        memmove(u->path, end ? end : "", strlen(end ? end : "") + 1);
        if (!*u->share) {
            *why = _("An smb address needs the share too: smb://server/share.");
            return 0;
        }
        if (!ok_chars(u->share, "._-$ ") || dots(u->share) || u->host[0] == '[' || strchr(u->host, '_')) {
            *why = _("That share or server has characters an smb address can't have.");
            return 0;
        }
    }
    return 1;
}

/* an smb share's folder name: smb:HOST:SHARE, smb:HOST:PORT:SHARE (the roothelper makes the same) */
static void smb_name(const Url *u, char *out, size_t n)
{
    if (u->port && u->port != 445)
        snprintf(out, n, "smb:%s:%d:%s", u->host, u->port, u->share);
    else
        snprintf(out, n, "smb:%s:%s", u->host, u->share);
}

/* and back: smb:nas:music → smb://nas/music/ */
static void smb_address(const char *name, char *out, size_t n)
{
    const char *rest = name + 4, *last = strrchr(rest, ':');
    snprintf(out, n, "smb://%.*s/%s/", (int) (last ? last - rest : 0), rest, last ? last + 1 : rest);
}

/* who, as the keyring and the folder name know it, written as the address: myserver, you@host,
 * you@host:2222 */
static void who_of(const Url *u, char *out, size_t n)
{
    char port[16] = "";
    if (u->port)
        snprintf(port, sizeof port, ":%d", u->port);
    snprintf(out, n, "%s%s%s%s%s", u->rsh ? "rsh:" : "", u->user, *u->user ? "@" : "", u->host, port);
}

/* ---- rsh: sshfs runs us as its "ssh" (ssh_command), we run rsh host <the server's sftp-server> ---- */
/* where sftp-server lives on the usual systems (Slackware, Debian, Arch, Fedora …) */
#define RSH_SERVER "for p in /usr/libexec/sftp-server /usr/lib/openssh/sftp-server /usr/lib/ssh/sftp-server " \
                   "/usr/libexec/openssh/sftp-server /usr/lib64/ssh/sftp-server; do [ -x $p ] && exec $p; done; " \
                   "echo slynx-mount: no-sftp-server >&2; exit 1"

/* rsh tries again and again when nothing answers: knock on its port first, 5 s at most.
 * 0 answers; else what to say (the same words rsh would) */
static const char *rsh_knock(const char *host)
{
    struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *ai = NULL, *i;
    if (getaddrinfo(host, "514", &hints, &ai) || !ai)
        return "Unknown host";
    const char *said = "Connection refused";
    for (i = ai; i; i = i->ai_next) {
        int fd = socket(i->ai_family, i->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0)
            continue;
        int r = connect(fd, i->ai_addr, i->ai_addrlen);
        if (r && errno == EINPROGRESS) {
            struct pollfd pf = { .fd = fd, .events = POLLOUT };
            int e = 0;
            socklen_t el = sizeof e;
            r = poll(&pf, 1, 5000) == 1 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el) && !e ? 0 : -1;
            if (r && !e)
                said = "timed out";
        }
        close(fd);
        if (!r) {
            said = NULL;
            break;
        }
    }
    freeaddrinfo(ai);
    return said;
}

static int rsh_wrap(int argc, char **argv)
{
    /* sshfs's ssh arguments: options, then -- (or not), the host, the subsystem; only the host counts */
    const char *host = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            host = i + 1 < argc ? argv[i + 1] : NULL;
            break;
        }
        if (argv[i][0] != '-' && !host)
            host = argv[i];
    }
    if (!host || host[0] == '-') {
        fprintf(stderr, "slynx-mount: no host for rsh\n");
        return 2;
    }
    char hb[400], *user = NULL;
    snprintf(hb, sizeof hb, "%s", host);
    char *at = strrchr(hb, '@'), *h = hb;
    if (at) {
        *at = 0;
        user = hb;
        h = at + 1;
    }
#ifdef SLYNX_MOUNT_TESTS
    const char *prog = getenv("SLYNX_MOUNT_RSH_PROG");     /* the tests' own: only in a test build */
#else
    const char *prog = NULL;            /* an installed slynx-mount never runs another program for rsh */
#endif
    const char *errf0 = getenv("SLYNX_MOUNT_RSH_ERR");
    const char *knock = prog && *prog ? NULL : rsh_knock(h);
    if (knock) {
        FILE *ef = errf0 && *errf0 ? fopen(errf0, "a") : NULL;
        fprintf(ef ? ef : stderr, "rsh %s: %s\n", h, knock);
        if (ef)
            fclose(ef);
        return 1;
    }
    char *av[8];
    int a = 0;
    av[a++] = (char *) (prog && *prog ? prog : "rsh");
    if (user && *user) {
        av[a++] = (char *) "-l";
        av[a++] = user;
    }
    av[a++] = h;
    av[a++] = (char *) RSH_SERVER;
    av[a] = NULL;
    const char *errf = getenv("SLYNX_MOUNT_RSH_ERR");     /* sshfs swallows our stderr: rsh's words go here */
    int fd = errf && *errf ? open(errf, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd >= 0) {
        dup2(fd, 2);                    /* dup2 clears close-on-exec for 2 */
        close(fd);
    }
    execvp(av[0], av);
    fprintf(stderr, "slynx-mount: rsh: %s\n", strerror(errno));
    return 127;
}

/* rsh's own last words */
static const char *rsh_explain(const char *err)
{
    if (strstr(err, "no-sftp-server"))
        return _("The server has no sftp-server program (OpenSSH's), which rsh:// needs there.");
    if (strstr(err, "Connection refused"))
        return _("Nothing answers rsh on that server (in.rshd isn't running there).");
    if (strstr(err, "timed out"))
        return _("The server doesn't answer.");
    if (strstr(err, "Permission denied") || strstr(err, "not allowed"))
        return _("The server didn't let you in: rsh needs your name in its ~/.rhosts or /etc/hosts.equiv.");
    if (strstr(err, "Unknown host") || strstr(err, "unknown host") || strstr(err, "Name or service not known"))
        return _("There's no server by that name.");
    if (strstr(err, "No such file or directory"))
        return _("That folder isn't there on the server.");
    return NULL;
}

static int net_dir(char *out, size_t n)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    if (!run || !*run)
        return 0;
    char slynx[PATH_MAX];
    snprintf(slynx, sizeof slynx, "%s/slynx", run);
    mkdir(slynx, 0700);
    if (!sx_fitsn(out, n, "%s/net", slynx))
        return 0;
    if (mkdir(out, 0700) && errno != EEXIST)
        return 0;
    struct stat st;                     /* ours, and nobody else's */
    return !lstat(out, &st) && S_ISDIR(st.st_mode) && st.st_uid == getuid();
}

static int mounted(const char *dir)
{
    FILE *f = setmntent("/proc/self/mounts", "r");
    struct mntent *e;
    int yes = 0;
    while (f && (e = getmntent(f)))
        yes |= !strcmp(e->mnt_dir, dir);
    if (f)
        endmntent(f);
    return yes;
}

/* run argv, its words on stderr into err (and its exit status back) */
static int run(char *const *argv, char *err, size_t n)
{
    int p[2];
    if (pipe2(p, O_CLOEXEC))
        return -1;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 2);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) {
            dup2(nul, 0);
            dup2(nul, 1);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    size_t len = 0;
    ssize_t r;
    while ((r = read(p[0], err + len, n - 1 - len)) > 0 && len + (size_t) r < n - 1)
        len += (size_t) r;
    err[len] = 0;
    char sink[512];
    while (read(p[0], sink, sizeof sink) > 0)      /* the rest, so it never blocks writing */
        ;
    close(p[0]);
    int st = 0;
    while (pid > 0 && waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    return pid > 0 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int in_path(const char *prog)
{
    const char *path = getenv("PATH");
    char buf[PATH_MAX];
    for (const char *p = path ? path : "/usr/bin:/bin"; *p;) {
        const char *e = strchr(p, ':');
        size_t l = e ? (size_t) (e - p) : strlen(p);
        snprintf(buf, sizeof buf, "%.*s/%s", (int) l, p, prog);
        if (!access(buf, X_OK))
            return 1;
        p += l + (e ? 1 : 0);
    }
    return 0;
}

/* sshfs's last words, said the way people understand them */
static const char *explain(const char *err)
{
    if (strstr(err, "REMOTE HOST IDENTIFICATION HAS CHANGED"))
        return _("The server's key has changed since last time. That can be an attack (someone in between). "
                 "Check with whoever runs the server; if it really changed, remove its old line from "
                 "~/.ssh/known_hosts.");
    if (strstr(err, "Host key verification failed"))
        return _("The server's fingerprint wasn't accepted, so nothing was connected.");
    if (strstr(err, "Permission denied"))
        return _("The server didn't let you in: a wrong password, or your key isn't accepted there.");
    if (strstr(err, "Could not resolve hostname"))
        return _("There's no server by that name.");
    if (strstr(err, "Connection refused") || strstr(err, "Connection reset by peer") || strstr(err, "Connection closed"))
        return _("The server refuses: nothing answers ssh on that port.");
    if (strstr(err, "timed out") || strstr(err, "No route to host") || strstr(err, "Network is unreachable"))
        return _("The server doesn't answer.");
    if (strstr(err, "No such file or directory"))
        return _("That folder isn't there on the server.");
    return NULL;
}

/* ---- askpass: ssh asks us (SSH_ASKPASS), we ask you ----------------------------------------------- */
static struct {
    int button, ticked;
    char text[1024];
} ANS;

static void answered(int button, const char *text, int ticked, void *data)
{
    SxApp *a = data;
    ANS.button = button;
    ANS.ticked = ticked;
    snprintf(ANS.text, sizeof ANS.text, "%s", text);
    a->quit = 1;
}

static int askpass(const char *prompt)
{
    const char *who = getenv("SLYNX_MOUNT_WHO"), *try_file = getenv("SLYNX_MOUNT_TRY");
    char low[2048];
    snprintf(low, sizeof low, "%s", prompt ? prompt : "");
    for (char *c = low; *c; c++)
        *c = (char) tolower((unsigned char) *c);
    /* the key's passphrase only when ssh itself asks for it, in its own words at the very start.
     * The server writes its own questions (keyboard-interactive) and they come here too: one that
     * says "passphrase" mustn't get your key's from the keyring. Everything else is the server's
     * password, which it may have */
    int key = prompt && !strncmp(prompt, "Enter passphrase for key '", 26);
    const char *const attrs[] = { "slynx-mount", who ? who : "", "kind", key ? "key" : "password", NULL };
    int question = strstr(low, "yes/no") != NULL;
    /* the first time a password is wanted: the keyring's, if it has one (asked once: wrong → you) */
    if (!question && try_file && access(try_file, F_OK)) {
        int fd = open(try_file, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0)
            close(fd);
        char pw[1024];
        if (sx_secret_get(attrs, pw, sizeof pw)) {
            printf("%s\n", pw);
            explicit_bzero(pw, sizeof pw);
            return 0;
        }
    }
    SxApp *a = sx_open();
    if (!a)
        return 1;                       /* no screen: ssh goes on without (keys, agent) */
    char text[3000];
    SxAskOpts o = { 0 };
    const char *b[2];
    const char *title;
    if (question) {                     /* a server seen for the first time: its fingerprint */
        snprintf(text, sizeof text, "%s\n\n%s", prompt,
                 _("The first connection to this server. If you can, compare the fingerprint with the "
                   "server's own (its admin knows it); it is remembered after this, and a change is "
                   "warned about."));
        b[0] = _("Cancel"), b[1] = _("Connect");
        title = _("A new server");
    } else {
        snprintf(text, sizeof text, "%s", prompt);
        o.value = "", o.select_to = -1, o.secret = 1;
        o.tick = key ? _("Remember the passphrase in the keyring") : _("Remember the password in the keyring");
        b[0] = _("Cancel"), b[1] = _("Connect");
        title = who ? who : _("Connect");
    }
    ANS.button = 0;
    sx_ask_full(a, NULL, title, text, b, 2, &o, answered, a);
    sx_main(a);
    sx_close(a);
    int rc = 1;
    if (ANS.button == 1) {
        if (question) {
            printf("yes\n");
        } else {
            printf("%s\n", ANS.text);
            if (ANS.ticked && who && *ANS.text) {
                char label[512];
                snprintf(label, sizeof label, "slynx-mount: %s%s", who, key ? " (key)" : "");
                if (sx_secret_store(label, attrs, ANS.text)) {
                    FILE *f = try_file ? fopen(try_file, "w") : NULL;   /* stored now: forgotten if it was wrong */
                    if (f) {
                        fputs("stored", f);
                        fclose(f);
                    }
                } else {                                    /* ssh has its answer first, then it's said */
                    fflush(stdout);
                    not_remembered();
                }
            }
        }
        rc = 0;
    }
    explicit_bzero(ANS.text, sizeof ANS.text);
    fflush(stdout);
    return rc;
}

/* ---- mount ---------------------------------------------------------------------------------------- */
/* the folder to open: the mount plus the address's path, if it is there on the server */
static int show(const char *mp, const char *path)
{
    char where[PATH_MAX * 2];
    snprintf(where, sizeof where, "%s%s", mp, *path && strcmp(path, "/") ? path : "");
    struct stat st;
    if (stat(where, &st) || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "%s\n", _("That folder isn't there on the server."));
        return 1;
    }
    printf("%s\n", where);
    return 0;
}


/* ---- smb: the kernel's cifs, mounted by slynx-roothelper (root may mount, nothing else) ---------- */
#ifndef LIBEXECDIR
#define LIBEXECDIR "/usr/local/libexec"
#endif

/* pkexec slynx-roothelper …, the password on its stdin (never in argv: ps shows that to everyone) */
static int run_root(char *const *argv, const char *pass, char *err, size_t n)
{
    int in[2], p[2];
    if (pipe2(in, O_CLOEXEC))
        return -1;
    if (pipe2(p, O_CLOEXEC)) {
        close(in[0]);
        close(in[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(p[1], 2);
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0)
            dup2(nul, 1);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(in[0]);
    close(p[1]);
    if (pid > 0) {
        size_t l = strlen(pass);
        ssize_t w1 = write(in[1], pass, l), w2 = write(in[1], "\n", 1);
        (void) w1, (void) w2;           /* it read less: it says why itself */
    }
    close(in[1]);
    size_t len = 0;
    ssize_t r;
    while ((r = read(p[0], err + len, n - 1 - len)) > 0 && len + (size_t) r < n - 1)
        len += (size_t) r;
    err[len] = 0;
    char sink[512];
    while (read(p[0], sink, sizeof sink) > 0)
        ;
    close(p[0]);
    int st = 0;
    while (pid > 0 && waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    return pid > 0 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* a slynx window asking for the password: 1 and it in out (ticked: remember it), 0 cancelled */
/* connected, but the keyring didn't take the password: said, so nobody wonders next time */
static void told(int button, void *data)
{
    (void) button; (void) data;
}

static void not_remembered(void)
{
    SxApp *a = sx_open();
    if (!a)
        return;
    char text[600];
    snprintf(text, sizeof text, "%s\n\n%s", _("Connected, but the password isn't remembered."), sx_secret_why());
    const char *b[1] = { _("OK") };
    sx_ask(a, NULL, _("Not remembered"), text, b, 1, told, NULL);
    sx_main(a);
    sx_close(a);
}

static int smb_ask(const char *title, const char *text, char *out, size_t n, int *ticked)
{
    SxApp *a = sx_open();
    if (!a)
        return 0;
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1, .tick = _("Remember the password in the keyring") };
    const char *b[2] = { _("Cancel"), _("Connect") };
    ANS.button = 0;
    sx_ask_full(a, NULL, title, text, b, 2, &o, answered, a);
    sx_main(a);
    sx_close(a);
    int ok = ANS.button == 1;
    snprintf(out, n, "%s", ok ? ANS.text : "");
    *ticked = ok && ANS.ticked;
    explicit_bzero(ANS.text, sizeof ANS.text);
    return ok;
}

static int do_mount_smb(const Url *u0, const char *dir)
{
    Url u = *u0;
    char name[400], mp[PATH_MAX + 500];
    smb_name(&u, name, sizeof name);
    snprintf(mp, sizeof mp, "%s/%s", dir, name);
    if (mounted(mp))
        return show(mp, u.path);
    if (!*u.user) {                     /* no user in the address: yours, as Samba expects */
        struct passwd *pw = getpwuid(getuid());
        snprintf(u.user, sizeof u.user, "%s", pw ? pw->pw_name : "guest");
    }
    if (!ok_chars(u.user, "._-")) {
        fprintf(stderr, "%s\n", _("That name has characters an smb address can't have."));
        return 2;
    }
    char who[400], port[16], helper[PATH_MAX];
    snprintf(who, sizeof who, "smb://%s@%s%s%.0d", u.user, u.host, u.port ? ":" : "", u.port);
    snprintf(port, sizeof port, "%d", u.port ? u.port : 445);
    snprintf(helper, sizeof helper, "%s/slynx-roothelper", LIBEXECDIR);
    if (access(helper, X_OK)) {
        fprintf(stderr, "%s\n", _("smb:// needs slynx-roothelper, which isn't installed."));
        return 3;
    }
    if (mkdir(mp, 0700) && errno != EEXIST) {
        fprintf(stderr, "%s: %s\n", mp, strerror(errno));
        return 3;
    }
    const char *const attrs[] = { "slynx-mount", who, "kind", "password", NULL };
    char *argv[] = { (char *) "pkexec", helper, (char *) "cifs-mount", u.host, port, u.share, u.user, NULL };
    char pass[1024], err[2048], title[500], text[1200];
    snprintf(title, sizeof title, "%s@%s", u.user, u.host);
    int from_keyring = sx_secret_get(attrs, pass, sizeof pass), ticked = 0, wrong = 0, old_wrong = 0;
    for (int tries = 0; tries < 4; tries++) {
        if (!from_keyring) {
            snprintf(text, sizeof text, "%s%s", wrong ? _("That password wasn't accepted. ") : "",
                     _("The password for the share:"));
            char line[1200], addr[600];
            smb_address(name, addr, sizeof addr);
            snprintf(line, sizeof line, "%.*s\n%.*s", (int) sizeof line / 2 - 1, text, (int) sizeof line / 2 - 1, addr);
            if (!smb_ask(title, line, pass, sizeof pass, &ticked)) {
                rmdir(mp);
                fprintf(stderr, "%s\n", _("Not connected."));
                return 1;
            }
        }
        int rc = run_root(argv, pass, err, sizeof err);
        if (rc == 0 && mounted(mp)) {
            int kept = 1;
            if (ticked && !from_keyring) {
                char label[600];
                snprintf(label, sizeof label, "slynx-mount: %s", who);
                kept = sx_secret_store(label, attrs, pass);
            } else if (old_wrong && !from_keyring) {
                sx_secret_clear(attrs);         /* another one works, and isn't to be remembered: the old one is wrong */
            }
            explicit_bzero(pass, sizeof pass);
            if (!kept)                          /* connected; that it isn't remembered is said */
                not_remembered();
            return show(mp, u.path);
        }
        if (strstr(err, "ERR denied")) {        /* wrong, or no rights on this share only: you are asked; a remembered
                                                 * one stays till another works (it's every share's of that server) */
            old_wrong |= from_keyring;
            from_keyring = 0;
            wrong = 1;
            continue;
        }
        explicit_bzero(pass, sizeof pass);
        rmdir(mp);
        const char *said = rc == 126 || rc == 127 ? _("Not allowed: polkit said no (or pkexec isn't there).")
                         : strstr(err, "ERR noshare") ? _("There's no share by that name on the server.")
                         : strstr(err, "ERR unknown") ? _("There's no server by that name.")
                         : strstr(err, "ERR unreachable") ? _("The server doesn't answer smb (port 445, or the one given).")
                         : strstr(err, "ERR nocifs") ? _("This system's kernel has no smb (cifs) support.")
                         : NULL;
        if (said) {
            fprintf(stderr, "%s\n", said);
        } else {
            char *e = strstr(err, "ERR ");
            e = e ? strchr(e, ':') : NULL;
            fprintf(stderr, "%s\n", e ? e + 2 : _("It couldn't be connected."));
        }
        return 1;
    }
    explicit_bzero(pass, sizeof pass);
    rmdir(mp);
    fprintf(stderr, "%s\n", _("The server didn't accept the password."));
    return 1;
}

static int do_mount(const char *url)
{
    Url u;
    const char *why = NULL;
    if (!url_parse(url, &u, &why)) {
        fprintf(stderr, "%s\n", why);
        return 2;
    }
    if (u.smb) {
        char sdir[PATH_MAX];
        if (!net_dir(sdir, sizeof sdir)) {
            fprintf(stderr, "%s\n", _("There's no place for network folders ($XDG_RUNTIME_DIR)."));
            return 3;
        }
        return do_mount_smb(&u, sdir);
    }
    if (!in_path("sshfs")) {
        fprintf(stderr, "%s\n", _("sftp:// needs sshfs, which isn't installed (Slackware: n/sshfs)."));
        return 3;
    }
#ifdef SLYNX_MOUNT_TESTS
    int test_rsh = getenv("SLYNX_MOUNT_RSH_PROG") != NULL;
#else
    int test_rsh = 0;
#endif
    if (u.rsh && !in_path("rsh") && !test_rsh) {
        fprintf(stderr, "%s\n", _("rsh:// needs rsh, which isn't installed (Slackware: n/netkit-rsh)."));
        return 3;
    }
    char dir[PATH_MAX], mp[PATH_MAX + 300], who[400];
    if (!net_dir(dir, sizeof dir)) {
        fprintf(stderr, "%s\n", _("There's no place for network folders ($XDG_RUNTIME_DIR)."));
        return 3;
    }
    who_of(&u, who, sizeof who);
    if (!sx_fits(mp, "%s/%s", dir, who)) {     /* a cut mount point would be another one */
        fprintf(stderr, "%s\n", _("The place's name is too long for a folder."));
        return 3;
    }
    /* one mount per server, at its root (as GVfs): the address's folder is where to go inside it */
    if (mounted(mp))
        return show(mp, u.path);
    if (mkdir(mp, 0700) && errno != EEXIST) {
        fprintf(stderr, "%s: %s\n", mp, strerror(errno));
        return 3;
    }
    /* ssh's questions come back to us as its SSH_ASKPASS */
    char self[PATH_MAX], try_file[PATH_MAX + 400], remote[1400], port[16];
    ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
    if (sl > 0)
        self[sl] = 0;
    if (sl > 0 && !u.rsh) {
        setenv("SSH_ASKPASS", self, 1);
        setenv("SSH_ASKPASS_REQUIRE", "force", 1);
    }
    char rshcmd[PATH_MAX + 32];
    if (u.rsh) {                        /* sshfs's "ssh" is us; we run rsh (rsh_wrap) */
        if (sl <= 0) {
            fprintf(stderr, "%s\n", _("It couldn't be connected."));
            return 3;
        }
        setenv("SLYNX_MOUNT_RSH_WRAP", "1", 1);
        snprintf(rshcmd, sizeof rshcmd, "ssh_command=%s", self);
    }
    char rsh_err[PATH_MAX + 400];
    if (!sx_fits(rsh_err, "%s/.%s.err", dir, who)) {
        fprintf(stderr, "%s\n", _("The place's name is too long for a folder."));
        return 3;
    }
    if (u.rsh) {
        unlink(rsh_err);
        setenv("SLYNX_MOUNT_RSH_ERR", rsh_err, 1);
    }
    if (!sx_fits(try_file, "%s/.%s.try", dir, who)) {
        fprintf(stderr, "%s\n", _("The place's name is too long for a folder."));
        return 3;
    }
    unlink(try_file);
    setenv("SLYNX_MOUNT_ASKPASS", "1", 1);
    setenv("SLYNX_MOUNT_WHO", who, 1);
    setenv("SLYNX_MOUNT_TRY", try_file, 1);
    snprintf(remote, sizeof remote, "%s%s%s:/", u.user, *u.user ? "@" : "", u.host);
    char *argv[16];
    int a = 0;
    argv[a++] = (char *) "sshfs";
    argv[a++] = (char *) "-o";
    argv[a++] = (char *) (u.rsh ? "reconnect,idmap=user" : "reconnect,ServerAliveInterval=15,ServerAliveCountMax=3,ConnectTimeout=10,idmap=user");
    if (u.rsh) {
        argv[a++] = (char *) "-o";
        argv[a++] = rshcmd;
    }
    if (u.port) {
        snprintf(port, sizeof port, "%d", u.port);
        argv[a++] = (char *) "-p";
        argv[a++] = port;
    }
#ifdef SLYNX_MOUNT_TESTS                /* the tests' own ssh config (not yours): only in a test build */
    const char *cfg = getenv("SLYNX_MOUNT_SSH_CONFIG");
    if (cfg && *cfg && !u.rsh) {
        argv[a++] = (char *) "-F";
        argv[a++] = (char *) cfg;
    }
#endif
    argv[a++] = remote;
    argv[a++] = mp;
    argv[a] = NULL;
    char err[8192];
    int rc = run(argv, err, sizeof err);
    char stored[16] = "";
    FILE *f = fopen(try_file, "r");
    if (f) {
        if (!fgets(stored, sizeof stored, f))
            stored[0] = 0;
        fclose(f);
    }
    unlink(try_file);
    if (u.rsh) {                        /* rsh's own words, before sshfs's */
        FILE *ef = fopen(rsh_err, "r");
        if (ef) {
            char said[2048];
            size_t l = fread(said, 1, sizeof said - 1, ef);
            said[l] = 0;
            fclose(ef);
            char both[sizeof err];
            snprintf(both, sizeof both, "%.*s\n%.*s", (int) sizeof both / 2 - 1, said, (int) sizeof both / 2 - 1, err);
            snprintf(err, sizeof err, "%s", both);
        }
        unlink(rsh_err);
    }
    if (rc == 0 && mounted(mp))
        return show(mp, u.path);
    if (!strcmp(stored, "stored") && strstr(err, "Permission denied")) {   /* remembered, but wrong */
        const char *const pw[] = { "slynx-mount", who, "kind", "password", NULL },
                         *const ky[] = { "slynx-mount", who, "kind", "key", NULL };
        sx_secret_clear(pw);
        sx_secret_clear(ky);
    }
    rmdir(mp);
    const char *said = u.rsh ? rsh_explain(err) : explain(err);
    if (said) {
        fprintf(stderr, "%s\n", said);
    } else {
        size_t l = strlen(err);
        while (l && (err[l - 1] == '\n' || err[l - 1] == ' '))
            err[--l] = 0;
        const char *last = strrchr(err, '\n');
        fprintf(stderr, "%s\n", *err ? (last ? last + 1 : err) : _("It couldn't be connected."));
    }
    return 1;
}

/* ---- list, unmount, clean -------------------------------------------------------------------------- */
static int do_list(void)
{
    char dir[PATH_MAX];
    if (!net_dir(dir, sizeof dir))
        return 0;
    size_t dl = strlen(dir);
    FILE *f = setmntent("/proc/self/mounts", "r");
    struct mntent *e;
    while (f && (e = getmntent(f)))
        if (!strncmp(e->mnt_dir, dir, dl) && e->mnt_dir[dl] == '/') {
            /* the folder's name is the address as you'd type it: myserver, you@host:2222; smb:nas:music */
            const char *nm = e->mnt_dir + dl + 1;
            if (!strncmp(nm, "smb:", 4)) {
                char addr[600];
                smb_address(nm, addr, sizeof addr);
                printf("%s\t%s\n", e->mnt_dir, addr);
            } else if (!strncmp(nm, "rsh:", 4)) {
                printf("%s\trsh://%s/\n", e->mnt_dir, nm + 4);
            } else {
                printf("%s\tsftp://%s/\n", e->mnt_dir, nm);
            }
        }
    if (f)
        endmntent(f);
    return 0;
}

static int unmount_dir(const char *mp)
{
    char err[2048];
    const char *base = strrchr(mp, '/');
    if (base && !strncmp(base + 1, "smb:", 4)) {      /* an smb share: root mounted it, root lets go */
        char helper[PATH_MAX];
        snprintf(helper, sizeof helper, "%s/slynx-roothelper", LIBEXECDIR);
        char *argv[] = { (char *) "pkexec", helper, (char *) "cifs-unmount", (char *) base + 1, NULL };
        if (run_root(argv, "", err, sizeof err) != 0) {
            fprintf(stderr, "%s\n", strstr(err, "ERR busy") ? _("Something still uses it (a program, or a terminal open in it). "
                                                                "Close that and try again.")
                                                             : _("It couldn't be let go of."));
            return 1;
        }
        rmdir(mp);
        return 0;
    }
    char *a3[] = { (char *) "fusermount3", (char *) "-u", (char *) mp, NULL };
    char *a2[] = { (char *) "fusermount", (char *) "-u", (char *) mp, NULL };
    int rc = run(in_path("fusermount3") ? a3 : a2, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "%s\n", strstr(err, "busy") ? _("Something still uses it (a program, or a terminal open in it). "
                                                          "Close that and try again.")
                                                       : (*err ? err : _("It couldn't be let go of.")));
        return 1;
    }
    rmdir(mp);
    return 0;
}

static int do_unmount(const char *what)
{
    char dir[PATH_MAX], mp[PATH_MAX + 300];
    if (!net_dir(dir, sizeof dir))
        return 1;
    if (!strncmp(what, "sftp://", 7) || !strncmp(what, "smb://", 6) || !strncmp(what, "rsh://", 6)) {
        Url u;
        const char *why;
        char who[400];
        if (!url_parse(what, &u, &why)) {
            fprintf(stderr, "%s\n", why);
            return 2;
        }
        if (u.smb)
            smb_name(&u, who, sizeof who);
        else
            who_of(&u, who, sizeof who);
        if (!sx_fits(mp, "%s/%s", dir, who)) {
            fprintf(stderr, "%s\n", _("The place's name is too long for a folder."));
            return 2;
        }
    } else {
        char real[PATH_MAX];
        snprintf(mp, sizeof mp, "%s", realpath(what, real) ? real : what);
    }
    size_t dl = strlen(dir);
    if (strncmp(mp, dir, dl) || mp[dl] != '/' || !mounted(mp)) {    /* only ours */
        fprintf(stderr, "%s\n", _("That isn't a network folder of slynx-mount."));
        return 2;
    }
    return unmount_dir(mp);
}

static int do_clean(void)
{
    char dir[PATH_MAX];
    if (!net_dir(dir, sizeof dir))
        return 0;
    FILE *f = setmntent("/proc/self/mounts", "r");
    struct mntent *e;
    size_t dl = strlen(dir);
    while (f && (e = getmntent(f))) {   /* a dead connection: let go, lazily */
        struct stat st;
        if (!strncmp(e->mnt_dir, dir, dl) && e->mnt_dir[dl] == '/' && stat(e->mnt_dir, &st) && errno == ENOTCONN) {
            char err[1024];
            char *a[] = { (char *) (in_path("fusermount3") ? "fusermount3" : "fusermount"), (char *) "-uz", e->mnt_dir, NULL };
            run(a, err, sizeof err);
        }
    }
    if (f)
        endmntent(f);
    char cmd[PATH_MAX];                 /* empty folders left behind: gone (rmdir never takes a full one) */
    DIR *d = opendir(dir);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        if (de->d_name[0] == '.')
            continue;
        if (!sx_fits(cmd, "%s/%s", dir, de->d_name))
            continue;
        if (!mounted(cmd))
            rmdir(cmd);
    }
    if (d)
        closedir(d);
    return 0;
}

int main(int argc, char **argv)
{
    sx_language_init();
    if (getenv("SLYNX_MOUNT_RSH_WRAP"))     /* sshfs runs us as its ssh: rsh instead */
        return rsh_wrap(argc, argv);
    if (getenv("SLYNX_MOUNT_ASKPASS"))      /* ssh asks us back */
        return askpass(argc > 1 ? argv[1] : "");
    if (sx_help(argc, argv, "slynx-mount"))
        return 0;
    if (argc == 2 && !strcmp(argv[1], "--list"))
        return do_list();
    if (argc == 2 && !strcmp(argv[1], "--clean"))
        return do_clean();
    if (argc == 3 && !strcmp(argv[1], "--unmount"))
        return do_unmount(argv[2]);
    if (argc == 2 && argv[1][0] != '-')
        return do_mount(argv[1]);
    fprintf(stderr, "%s", _("usage: slynx-mount sftp://[user@]host[:port][/folder] | smb://[user@]host[:port]/share[/folder]\n"
                            "       slynx-mount rsh://[user@]host[/folder]   (no encryption: for networks you trust)\n"
                            "       slynx-mount --list | --unmount FOLDER|ADDRESS | --clean\n"));
    return 2;
}
