/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper sshd …: who may log in over SSH, and how (slynxsys → Security → SSH).
 *
 *   sshd apply              stdin: "login keys|password|code" and "root no|key"; the settings
 *                           written, checked by sshd -t, sshd told (SIGHUP: open sessions stay).
 *                           Also, so one Apply asks the password once: "reach nobody|lan|all" with
 *                           "port N" (the firewall's row for SSH) and "nets now" ("your network"
 *                           taken anew); only when /etc/slynx/firewall.conf is there, never made here
 *                           (that would switch a firewall on behind the user's back)
 *   sshd new-device on|off  "Let a new device in": passwords allowed for 10 minutes (keys only mode)
 *   sshd code-new           a phone code for the caller: secret and rescue codes on stdout, kept
 *                           aside until code-confirm
 *   sshd code-confirm CODE  the first code from the app: right, and the phone code is the caller's
 *   sshd code-remove        the caller's phone code gone
 *
 * What it touches, and nothing else:
 *
 *   /etc/ssh/sshd_slynx.conf   ours, written whole each time (root's, 0644)
 *   /etc/ssh/sshd_config       one line at the very top, once: Include /etc/ssh/sshd_slynx.conf
 *                              (sshd takes the first value it meets, so ours win; the rest of the
 *                              file is never edited; that line away and all of this is undone).
 *                              Only our file: the sshd_config.d folder stays as unread as it was
 *   /etc/pam.d/sshd            "Keys, or password + phone code" only: one line (and a comment)
 *                              before the first auth line (Debian/Ubuntu: before "@include
 *                              common-auth"); taken out again in the other modes
 *   /run/slynx-sshd/new-device.conf  the new device's 10 minutes; /run is empty after a reboot, so a
 *                              reboot closes it too. Our file includes it first, so it wins
 *   /etc/slynx/totp/           the phone codes (../totp/totp.c), pending/ for ones not confirmed
 *
 * Every write: the old texts kept in memory, the new ones written beside and renamed over; then
 * sshd -t. Not happy: all put back as they were, sshd not told. The caller is PKEXEC_UID (only
 * pkexec sets it); a code is only ever the caller's own. Guards: "keys" needs a key in the caller's
 * authorized_keys (read as the caller), "code" needs the caller's phone code. */
#define _GNU_SOURCE
#include "roothelper.h"
#include "../totp/totp.h"
#include "../slynxsys/fw.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SSHD_BIN "/usr/sbin/sshd"
#define SSHD_CONFIG "/etc/ssh/sshd_config"
#define SLYNX_CONF "/etc/ssh/sshd_slynx.conf"
#define PAM_SSHD "/etc/pam.d/sshd"
#define RUN_DIR "/run/slynx-sshd"
#define NEW_DEVICE RUN_DIR "/new-device.conf"
#define INCLUDE_LINE "Include " SLYNX_CONF
#define PAM_MARK "# slynx: the phone code (slynxsys -> Security -> SSH)"
#define NEW_DEVICE_MIN 10
#ifndef PAMDIR
#define PAMDIR "/usr/local/lib64/security"
#endif

static int fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("slynx-roothelper: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return 1;
}

/* the caller: who ran pkexec */
static struct passwd *caller(void)
{
    const char *u = getenv("PKEXEC_UID");
    if (!u || !*u || strspn(u, "0123456789") != strlen(u) || strlen(u) > 9)
        return NULL;
    struct passwd *pw = getpwuid((uid_t) atol(u));
    return pw && totp_name_ok(pw->pw_name) ? pw : NULL;
}

/* a whole small file into memory (NULL: not there, "" for an empty one); *len its size */
char *rh_slurp(const char *path, size_t max)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || (size_t) st.st_size > max) {
        close(fd);
        return NULL;
    }
    char *b = malloc((size_t) st.st_size + 1);
    ssize_t n = b ? read(fd, b, (size_t) st.st_size) : -1;
    close(fd);
    if (n != st.st_size) {
        free(b);
        return NULL;
    }
    b[n] = 0;
    return b;
}

int rh_write_all(int fd, const void *buf, size_t n)
{
    const unsigned char *p = buf;
    while (n > 0) {
        ssize_t k = write(fd, p, n);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        p += (size_t) k;
        n -= (size_t) k;
    }
    return 1;
}

/* written beside and renamed over: the file is either the old or the new one, never half */
int rh_put(const char *path, const char *text, mode_t mode)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.slynx-new", path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    size_t n = strlen(text);
    int ok = fd >= 0 && fchmod(fd, mode) == 0 && rh_write_all(fd, text, n) && fsync(fd) == 0;
    if (fd >= 0)
        close(fd);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* a file as it was: written back, or gone when it wasn't there */
/* a file's permissions as they are (Fedora's sshd_config is root's alone), dflt when it isn't there */
static mode_t mode_now(const char *path, mode_t dflt)
{
    struct stat st;
    return stat(path, &st) == 0 ? st.st_mode & 07777 : dflt;
}

static void restore(const char *path, const char *old, mode_t mode)
{
    if (old)
        rh_put(path, old, mode);
    else
        unlink(path);
}

/* sshd -t: 1 when sshd is happy with the config; its complaint into why */
static int sshd_ok(char *why, size_t n)
{
    int p[2];
    *why = 0;
    if (pipe2(p, O_CLOEXEC) != 0)
        return 0;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 2);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 1);
        execl(SSHD_BIN, "sshd", "-t", (char *) NULL);
        _exit(127);
    }
    close(p[1]);
    size_t k = 0;
    ssize_t r;
    while (pid > 0 && (r = read(p[0], why + k, n - 1 - k)) > 0 && k + (size_t) r < n - 1)
        k += (size_t) r;
    why[k] = 0;
    close(p[0]);
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid)
        return 0;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* the running sshd (the listener) told to read its config again; 0 when none runs */
static int sshd_reload(void)
{
    const char *const PIDS[] = { "/run/sshd.pid", "/var/run/sshd.pid", NULL };
    for (int i = 0; PIDS[i]; i++) {
        FILE *f = fopen(PIDS[i], "re");
        int pid = 0;
        if (f) {
            if (fscanf(f, "%d", &pid) != 1)
                pid = 0;
            fclose(f);
        }
        char p[64], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%d/comm", pid);
        f = pid > 1 ? fopen(p, "re") : NULL;
        if (f) {
            if (fgets(comm, sizeof comm, f))
                comm[strcspn(comm, "\n")] = 0;
            fclose(f);
        }
        if (!strcmp(comm, "sshd") && kill(pid, SIGHUP) == 0)
            return 1;
    }
    return 0;
}

/* no listener, but systemd starts sshd for each connection (Ubuntu's ssh.socket, sshd.socket
 * elsewhere): then each new login reads the settings anew, there's nothing to tell */
static int sshd_by_socket(void)
{
    if (access("/run/systemd/system", F_OK) != 0)
        return 0;
    const char *const UNITS[] = { "ssh.socket", "sshd.socket", NULL };
    for (int i = 0; UNITS[i]; i++) {
        pid_t pid = fork();
        if (pid == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0)
                dup2(nul, 1), dup2(nul, 2);
            execlp("systemctl", "systemctl", "--quiet", "is-active", UNITS[i], (char *) NULL);
            _exit(127);
        }
        int st = 0;
        if (pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0)
            return 1;
    }
    return 0;
}

/* how sshd took it, in words for the page */
static const char *sshd_told(void)
{
    if (sshd_reload())
        return "applied";
    if (sshd_by_socket())
        return "applied (sshd starts for each connection: the next login uses it)";
    return "saved (sshd isn't running)";
}

/* how many keys the caller's authorized_keys holds, read as the caller (never as root: it's
 * the caller's file, and their home is theirs to fill with links) */
static int caller_keys(const struct passwd *pw)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (setgroups(0, NULL) != 0 || setresgid(pw->pw_gid, pw->pw_gid, pw->pw_gid) != 0 ||
            setresuid(pw->pw_uid, pw->pw_uid, pw->pw_uid) != 0 || geteuid() == 0)
            _exit(0);
        char path[512];
        snprintf(path, sizeof path, "%s/.ssh/authorized_keys", pw->pw_dir);
        FILE *f = fopen(path, "re");
        int n = 0;
        char *line = NULL;
        size_t cap = 0;
        while (f && getline(&line, &cap, f) > 0 && n < 100) {
            char *l = line + strspn(line, " \t");
            if (*l && *l != '#' && *l != '\n' && (strstr(l, "ssh-") || strstr(l, "ecdsa-")))
                n++;
        }
        _exit(n);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st))
        return 0;
    return WEXITSTATUS(st);
}

/* what sshd really uses for this user ("authorizedkeysfile", "strictmodes"): its own answer, "" when it gives none */
static void sshd_says(const struct passwd *pw, const char *key, char *out, size_t n)
{
    char who[200], line[2048];
    snprintf(who, sizeof who, "user=%.100s,host=localhost,addr=127.0.0.1", pw->pw_name);
    *out = 0;
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 2);
        execl(SSHD_BIN, "sshd", "-T", "-C", who, (char *) NULL);
        _exit(127);
    }
    close(p[1]);
    FILE *f = fdopen(p[0], "r");
    size_t k = strlen(key);
    while (f && fgets(line, sizeof line, f))
        if (!strncasecmp(line, key, k) && line[k] == ' ') {
            line[strcspn(line, "\r\n")] = 0;
            snprintf(out, n, "%s", line + k + 1);
        }
    if (f)
        fclose(f);
    else
        close(p[0]);
    if (pid > 0)
        waitpid(pid, NULL, 0);
}

/* would sshd take a key of this user's? 1 yes; else why, in words. Its own rules: the files AuthorizedKeysFile names, and
 * (StrictModes) neither the file nor a folder up to the home may be another person's, or writable for others. Looked at as
 * the user, never as root */
static int key_taken(const struct passwd *pw, char *why, size_t n)
{
    char files[1024], strict[16];
    sshd_says(pw, "authorizedkeysfile", files, sizeof files);
    sshd_says(pw, "strictmodes", strict, sizeof strict);
    if (!*files)
        snprintf(files, sizeof files, ".ssh/authorized_keys .ssh/authorized_keys2");
    int p[2];
    snprintf(why, n, "there's no key in %.700s", files);
    if (pipe2(p, O_CLOEXEC) != 0)
        return 0;
    pid_t pid = fork();
    if (pid == 0) {
        if (setgroups(0, NULL) != 0 || setresgid(pw->pw_gid, pw->pw_gid, pw->pw_gid) != 0 ||
            setresuid(pw->pw_uid, pw->pw_uid, pw->pw_uid) != 0 || (pw->pw_uid && geteuid() == 0))
            _exit(2);
        char said[700] = "", home[PATH_MAX];
        if (!realpath(pw->pw_dir, home))
            snprintf(home, sizeof home, "%s", pw->pw_dir);
        for (char *save = NULL, *w = strtok_r(files, " ", &save); w; w = strtok_r(NULL, " ", &save)) {
            char path[PATH_MAX] = "", real[PATH_MAX];
            size_t k = 0;
            if (*w != '/' && strncmp(w, "%h", 2))
                k = (size_t) snprintf(path, sizeof path, "%s/", pw->pw_dir);
            for (const char *c = w; *c && k + 2 < sizeof path; c++) {
                if (*c == '%' && c[1] && strchr("hu%", c[1])) {     /* sshd's own words for them */
                    c++;
                    k += (size_t) snprintf(path + k, sizeof path - k, "%s", *c == 'h' ? pw->pw_dir : *c == 'u' ? pw->pw_name : "%");
                    if (k >= sizeof path)
                        break;
                } else {
                    path[k++] = *c, path[k] = 0;
                }
            }
            FILE *f = fopen(path, "re");
            int keys = 0;
            char *line = NULL;
            size_t cap = 0;
            while (f && getline(&line, &cap, f) > 0 && !keys) {
                char *l = line + strspn(line, " \t");
                keys = *l && *l != '#' && *l != '\n' && (strstr(l, "ssh-") || strstr(l, "ecdsa-"));
            }
            if (f)
                fclose(f);
            if (!keys || !realpath(path, real))
                continue;
            int bad = 0;
            while (strcasecmp(strict, "no") && !bad) {      /* the file, then its folders, the home the last */
                struct stat st;
                if (stat(real, &st) != 0 || (st.st_uid != 0 && st.st_uid != pw->pw_uid) || (st.st_mode & 022)) {
                    bad = 1;
                    snprintf(said, sizeof said, st.st_uid != 0 && st.st_uid != pw->pw_uid ? "%.500s belongs to somebody else"
                             : "others may write to %.500s (chmod go-w on it)", real);
                }
                char *slash = strrchr(real, '/');
                if (!strcmp(real, home) || !slash || slash == real)
                    break;
                *slash = 0;
            }
            if (!bad)
                _exit(0);
        }
        if (*said && write(p[1], said, strlen(said)) < 0)
            _exit(1);
        _exit(1);
    }
    close(p[1]);
    char said[700];
    ssize_t k = read(p[0], said, sizeof said - 1);
    close(p[0]);
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st))
        return 0;
    if (k > 0)
        said[k] = 0, snprintf(why, n, "%s", said);
    return WEXITSTATUS(st) == 0;
}

/* our folders: made if missing, and they must be root's with nobody else writing */
static int own_dir(const char *path, mode_t mode)
{
    if (mkdir(path, mode) == 0)
        return chmod(path, mode) == 0;
    struct stat st;
    return errno == EEXIST && lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 022);
}

/* sshd_config with our Include as its first line (the same text when it already is) */
static char *with_include(const char *cfg)
{
    const char *l = cfg;
    while (*l) {                        /* already there, anywhere before the first setting? */
        const char *e = strchr(l, '\n');
        size_t n = e ? (size_t) (e - l) : strlen(l);
        const char *s = l + strspn(l, " \t");
        if (n >= strlen(INCLUDE_LINE) && !strncmp(s, INCLUDE_LINE, strlen(INCLUDE_LINE)) &&
            (s[strlen(INCLUDE_LINE)] == '\n' || !s[strlen(INCLUDE_LINE)] || s[strlen(INCLUDE_LINE)] == ' '))
            return strdup(cfg);
        if (*s && *s != '#' && *s != '\n')
            break;
        if (!e)
            break;
        l = e + 1;
    }
    char *out;
    if (asprintf(&out, "# slynx: its SSH settings come first (slynxsys -> Security -> SSH). This line away\n"
                       "# and sshd is as before.\n" INCLUDE_LINE "\n%s", cfg) < 0)
        return NULL;
    return out;
}

/* /etc/pam.d/sshd with our line (want) or without it */
static char *pam_with(const char *pam, int want)
{
    size_t n = strlen(pam);
    char *out = malloc(n + 512);
    if (!out)
        return NULL;
    size_t k = 0;
    int put_ours = !want;               /* without: nothing to put */
    const char *l = pam;
    while (*l) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t) (e - l + 1) : strlen(l);
        const char *s = l + strspn(l, " \t");
        /* ours: the mark, or a line naming our module; looked for in this line only */
        int ours = !strncmp(s, PAM_MARK, strlen(PAM_MARK)) || memmem(l, len, "/pam_slynx_totp.so", 18) != NULL;
        /* the first auth line: "auth …" (Slackware, Arch, Fedora, openSUSE), or Debian's and
         * Ubuntu's "@include common-auth", which is all their sshd file has for it */
        int auth_line = (!strncmp(s, "auth", 4) && (s[4] == ' ' || s[4] == '\t')) ||
                        (!strncmp(s, "@include", 8) && (s[8] == ' ' || s[8] == '\t') &&
                         !strncmp(s + 8 + strspn(s + 8, " \t"), "common-auth", 11));
        if (!put_ours && auth_line) {
            k += (size_t) sprintf(out + k, "%s\nauth            required        %s/pam_slynx_totp.so\n", PAM_MARK, PAMDIR);
            put_ours = 1;
        }
        if (!ours) {
            memcpy(out + k, l, len);
            k += len;
        }
        l += len;
    }
    out[k] = 0;
    if (!put_ours) {                    /* no auth line at all: not a pam file we understand */
        free(out);
        return NULL;
    }
    return out;
}

static int mode_of(const char *conf)
{
    if (!conf)
        return -1;
    int pw = strstr(conf, "\nPasswordAuthentication yes") != NULL, kb = strstr(conf, "\nKbdInteractiveAuthentication yes") != NULL;
    return kb ? 2 : pw ? 1 : 0;         /* 0 keys, 1 password, 2 code */
}

/* the firewall's row for SSH (and "your network" taken anew): through our own "firewall apply",
 * which checks the text and loads it, as the firewall page does. Never makes a firewall.conf. 0: it didn't work */
static int firewall_row(int port, int reach, int nets_now)
{
    Fw f;
    if (!fw_read(&f, FW_CONF)) {
        puts("the firewall isn't set up (Security -> Firewall): SSH's row left alone");
        return 1;
    }
    if (nets_now) {
        f.n4 = f.n6 = 0;
        fw_local_nets(&f);
    }
    if (reach >= 0)
        fw_set(&f, 1, port, reach);
    static char text[16384];
    fw_text(&f, text, sizeof text);
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) {
        fail("the firewall couldn't be changed");
        return 0;                       /* (fail's own 1 is an exit code: here it would say "done") */
    }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[0], 0);
        execl("/proc/self/exe", "slynx-roothelper", "firewall", "apply", (char *) NULL);
        _exit(127);
    }
    close(p[0]);
    size_t n = strlen(text);
    int wrote = pid > 0 && write(p[1], text, n) == (ssize_t) n;
    close(p[1]);
    int st = 0;
    if (!wrote || waitpid(pid, &st, 0) != pid || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        fail("SSH's logins are changed, but the firewall didn't take its row");
        return 0;
    }
    puts("firewall: SSH's row changed");
    return 1;
}

static int apply(void)
{
    char in[1024];
    size_t n = fread(in, 1, sizeof in - 1, stdin);
    in[n] = 0;
    int login = -1, root = -1, reach = -1, port = 0, nets_now = 0;
    char *save = NULL;
    for (char *l = strtok_r(in, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        int pn = 0, used = 0;
        if (sscanf(l, "port %5d%n", &pn, &used) == 1 && !l[used] && pn >= 1 && pn <= 65535) port = pn;
        else if (!strcmp(l, "reach nobody")) reach = FW_BLOCK;
        else if (!strcmp(l, "reach lan")) reach = FW_LAN;
        else if (!strcmp(l, "reach all")) reach = FW_ALL;
        else if (!strcmp(l, "nets now")) nets_now = 1;
        else if (!strcmp(l, "login keys")) login = 0;
        else if (!strcmp(l, "login password")) login = 1;
        else if (!strcmp(l, "login code")) login = 2;
        else if (!strcmp(l, "root no")) root = 0;
        else if (!strcmp(l, "root key")) root = 1;
        else if (*l) return fail("not a setting: %.60s", l);
    }
    if (login < 0 || root < 0)
        return fail("both \"login\" and \"root\" are needed");
    if ((reach >= 0 || nets_now) && !port)
        return fail("\"reach\" and \"nets now\" need the \"port\"");
    struct passwd *pw = caller();
    if (!pw)
        return fail("run through pkexec");
    if (login == 0 && caller_keys(pw) == 0)
        return fail("Keys only, but there's no key in your authorized_keys: you couldn't log in any more.");
    char why_not[800];
    if (login == 0 && !key_taken(pw, why_not, sizeof why_not))
        return fail("Keys only, but sshd wouldn't take your key: %s.", why_not);
    if (login == 2) {
        int dfd = totp_dir_open(TOTP_DIR);
        Totp t;
        int have = dfd >= 0 && totp_load(dfd, pw->pw_name, &t) == 1;
        if (dfd >= 0)
            totp_wipe(&t), close(dfd);
        if (!have)
            return fail("Set up your phone code first.");
    }
    char *cfg = rh_slurp(SSHD_CONFIG, 1 << 20), *old_ours = rh_slurp(SLYNX_CONF, 1 << 16), *pam = rh_slurp(PAM_SSHD, 1 << 16);
    if (!cfg)
        return fail("%s can't be read", SSHD_CONFIG);
    if (login == 2 && !pam)
        return fail("%s can't be read: no phone code without it", PAM_SSHD);
    static const char *const PW[] = { "no", "yes", "no" }, *const KB[] = { "no", "no", "yes" };
    char ours[1024];
    snprintf(ours, sizeof ours,
             "# slynx: who may log in over SSH, and how (slynxsys -> Security -> SSH). Made by slynx-roothelper;\n"
             "# what is changed here is overwritten. sshd takes the first value it meets: these come before\n"
             "# sshd_config's own (its first line includes this file).\n"
             "#\n"
             "# \"Let a new device in\": its 10 minutes, while they last (/run: gone at a reboot)\n"
             "Include " RUN_DIR "/*.conf\n"
             "PermitRootLogin %s\n"
             "PubkeyAuthentication yes\n"
             "PermitEmptyPasswords no\n"
             "UsePAM yes\n"
             "PasswordAuthentication %s\n"
             "KbdInteractiveAuthentication %s\n",
             root ? "prohibit-password" : "no", PW[login], KB[login]);
    char *new_cfg = with_include(cfg), *new_pam = pam ? pam_with(pam, login == 2) : NULL;
    if (!new_cfg || (pam && !new_pam)) {
        free(cfg), free(old_ours), free(pam), free(new_cfg), free(new_pam);
        return fail("%s isn't a file slynx understands", new_cfg ? PAM_SSHD : SSHD_CONFIG);
    }
    unlink(NEW_DEVICE);                 /* a new choice: an open new-device window closes */
    mode_t cm = mode_now(SSHD_CONFIG, 0600), pm = mode_now(PAM_SSHD, 0644);
    int ok = rh_put(SLYNX_CONF, ours, 0644) && rh_put(SSHD_CONFIG, new_cfg, cm) && (!pam || rh_put(PAM_SSHD, new_pam, pm));
    char why[2048] = "";
    if (ok)
        ok = sshd_ok(why, sizeof why);
    if (!ok) {
        restore(SLYNX_CONF, old_ours, 0644);
        restore(SSHD_CONFIG, cfg, cm);
        if (pam)
            restore(PAM_SSHD, pam, pm);
        fail("sshd didn't take it, nothing changed. %s", why);
    } else {
        printf("%s\n", sshd_told());
        if ((reach >= 0 || nets_now) && !firewall_row(port, reach, nets_now))
            ok = 0;
    }
    free(cfg), free(old_ours), free(pam), free(new_cfg), free(new_pam);
    return !ok;
}

/* seconds since the computer started, asleep or not: a clock nobody sets (the new device's window) */
static long long since_boot(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_BOOTTIME, &t) == 0 ? (long long) t.tv_sec : 0;
}

/* its 10 minutes are over and it's still there (what should have closed it was killed): closed now, whatever
 * this run is about */
static void new_device_expired(void)
{
    char *now = rh_slurp(NEW_DEVICE, 4096), *b = now ? strstr(now, " boot ") : NULL;
    if (now && (!b || atoll(b + 6) <= since_boot())) {
        unlink(NEW_DEVICE);
        sshd_reload();
    }
    free(now);
}

static volatile sig_atomic_t CLOSE_NOW;
static void close_now(int sig)
{
    (void) sig;
    CLOSE_NOW = 1;
}

/* the new device's window: passwords for 10 minutes. A process of its own closes it again */
static int new_device(const char *what)
{
    if (!caller())
        return fail("run through pkexec");
    if (!strcmp(what, "off")) {
        unlink(NEW_DEVICE);
        sshd_reload();
        puts("closed");
        return 0;
    }
    if (strcmp(what, "on"))
        return fail("new-device on|off");
    char *ours = rh_slurp(SLYNX_CONF, 1 << 16);
    int mode = mode_of(ours);
    free(ours);
    if (mode != 0)
        return fail("only for \"Keys only\" (passwords are allowed already)");
    if (!own_dir(RUN_DIR, 0755))
        return fail("%s isn't root's alone", RUN_DIR);
    long long until = (long long) time(NULL) + NEW_DEVICE_MIN * 60, boot = since_boot() + NEW_DEVICE_MIN * 60;
    char text[256];
    snprintf(text, sizeof text, "# slynx: \"Let a new device in\", until %lld boot %lld (then this file goes)\nPasswordAuthentication yes\n",
             until, boot);
    char why[2048];
    if (!rh_put(NEW_DEVICE, text, 0644) || !sshd_ok(why, sizeof why)) {
        unlink(NEW_DEVICE);
        return fail("sshd didn't take it. %s", why);
    }
    sshd_reload();
    printf("open until %lld\n", until);
    fflush(stdout);
    pid_t pid = fork();                 /* the one that closes it */
    if (pid == 0) {
        setsid();
        if (fork() != 0)
            _exit(0);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 1), dup2(nul, 2);
        FILE *oom = fopen("/proc/self/oom_score_adj", "w");     /* memory runs short: not this one */
        if (oom) {
            fputs("-1000", oom);
            fclose(oom);
        }
        signal(SIGTERM, close_now);     /* told to go: closed first */
        while (since_boot() < boot && !CLOSE_NOW)
            sleep(5);
        char *now = rh_slurp(NEW_DEVICE, 4096);
        if (now && !strcmp(now, text)) {   /* still ours, the same window: closed */
            unlink(NEW_DEVICE);
            sshd_reload();
        }
        free(now);
        _exit(0);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
    return 0;
}

/* the caller's phone code: made (pending), confirmed, removed */
static int code(int argc, char **argv)
{
    struct passwd *pw = caller();
    if (!pw)
        return fail("run through pkexec");
    if (!own_dir("/etc/slynx", 0755) || !own_dir(TOTP_DIR, 0711) || !own_dir(TOTP_DIR "/pending", 0700))
        return fail("%s isn't root's alone", TOTP_DIR);
    int pend = totp_dir_open(TOTP_DIR "/pending");
    if (pend < 0)
        return fail("%s/pending can't be used", TOTP_DIR);
    int rc = 1;
    if (!strcmp(argv[1], "code-new")) {
        Totp t;
        char secret[128], codes[TOTP_RESCUE][10];
        if (totp_new(&t, secret, sizeof secret, codes) && totp_save(pend, pw->pw_name, &t)) {
            printf("user %s\nsecret %s\n", pw->pw_name, secret);
            for (int i = 0; i < TOTP_RESCUE; i++)
                printf("rescue %s\n", codes[i]);
            rc = 0;
        } else {
            fail("no phone code could be made");
        }
        totp_wipe(&t);
        explicit_bzero(secret, sizeof secret);
        explicit_bzero(codes, sizeof codes);
    } else if (!strcmp(argv[1], "code-confirm") && argc >= 3) {
        Totp t;
        int dfd = -1;
        if (totp_load(pend, pw->pw_name, &t) != 1) {
            fail("make a new phone code first");
        } else if (totp_check(&t, argv[2], (long long) time(NULL)) != TOTP_OK) {
            totp_save(pend, pw->pw_name, &t);   /* the tries count here too */
            fail("That code isn't right. Check the phone's clock, or wait for the next code.");
        } else if ((dfd = totp_dir_open(TOTP_DIR)) < 0 || !totp_save(dfd, pw->pw_name, &t)) {
            fail("the phone code couldn't be kept");
        } else {
            unlinkat(pend, pw->pw_name, 0);
            puts("confirmed");
            rc = 0;
        }
        if (dfd >= 0)
            close(dfd);
        totp_wipe(&t);
    } else if (!strcmp(argv[1], "code-remove")) {
        int dfd = totp_dir_open(TOTP_DIR);
        unlinkat(pend, pw->pw_name, 0);
        if (dfd >= 0) {
            unlinkat(dfd, pw->pw_name, 0);
            close(dfd);
        }
        char *ours = rh_slurp(SLYNX_CONF, 1 << 16);
        printf("%s\n", mode_of(ours) == 2 ? "removed; password logins for you fail now (keys still work)" : "removed");
        free(ours);
        rc = 0;
    } else {
        fail("code-new | code-confirm CODE | code-remove");
    }
    close(pend);
    return rc;
}

int sshd_root(int argc, char **argv)
{
    if (geteuid() != 0)
        return fail("needs root (slynxsys asks through pkexec)");
    new_device_expired();
    if (argc >= 3 && !strcmp(argv[1], "sshd") && !strcmp(argv[2], "apply"))
        return apply();
    if (argc >= 4 && !strcmp(argv[2], "new-device"))
        return new_device(argv[3]);
    if (argc >= 3 && !strncmp(argv[2], "code-", 5))
        return code(argc - 1, argv + 1);
    return fail("sshd apply | new-device on|off | code-new | code-confirm CODE | code-remove");
}
